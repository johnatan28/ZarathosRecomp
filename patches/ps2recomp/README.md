# Patches do PS2Recomp (runtime, IOP e recompilador)

Mudanças no [PS2Recomp](https://github.com/ran-j/PS2Recomp) feitas num port independente da versão
**PAL `SLES-543.17`**, que chegou à gameplay da primeira fase. Quase tudo é genérico (vale para qualquer
build do jogo e para outros jogos). As notas técnicas, com causas e endereços, estão em
`context/04-pal-sles54317-notes.md`.

- **Base:** `ran-j/PS2Recomp` no commit `e563698` ("GIF: treat FLG=3 like IMAGE everywhere a GIFtag is
  parsed (#384)", 2026-10-23).
- **Tamanho:** 50 arquivos, +7.325 / −787 linhas.
- **Não contém** nada derivado do jogo:
  - o `register_functions.cpp` gerado fica de fora;
  - o `ps2xRuntime/src/lib/vu/vu1_gen.inl` vai como um *stub* vazio (ver "Blocos compilados do VU1").

> **Personagem invisível / modelos colapsados num ponto:** se o seu `tools/PS2Recomp` é anterior a
> 2026-11-24, ele traduz `SQRT.S` com o registrador errado (ver "EE: kernel, escalonador e recompilador").
> Para corrigir, use um PS2Recomp a partir do commit `ccc1655` ou este patch e gere o código de novo. Outra
> opção é rodar `tools/patch_fpu_sqrt.py` no código que já foi gerado.

## Como aplicar

```powershell
cd tools/PS2Recomp
git checkout e563698
git apply --whitespace=nowarn ../../patches/ps2recomp/0001-ghost-rider-runtime.patch
```

Depois, recompile o PS2Recomp. O patch faz três mudanças no CMake:
- acrescenta `gs_threaded_backend.cpp` ao `ps2xRuntime`;
- liga `/Ob2` no `ps2_runtime` e no `ps2_iop` em RelWithDebInfo (o Release já usa);
- permite apontar o zip do FFmpeg para um arquivo local com `-DFFMPEG_PREBUILT_URL=...`.

## O que muda

### SIF / IOP
- **Comandos SIF do EE chegam ao IOP:** o `sceSifSendCmd` agora é entregue aos handlers registrados pelo
  `sifcmd:AddCmdHandler` dos módulos IOP (`IopRpcBridge` → `deliverEeCommand` → `PS2IopTransport::deliverSifCommand`),
  e os dados extras vêm de `$t0`/`$t1`, como manda a ABI do EE. É isso que faltava para o handshake do
  `RWA.IRX` (RenderWare Audio) funcionar sem respostas sintetizadas.
- Gancho `setEeSifSendCmdFilter` em `game_overrides`, para um jogo responder comandos no EE (usado pelo
  "dispositivo de áudio nulo" da versão PAL).
- Desempenho do IOP:
  - leituras de RAM inline;
  - DMA pendente checado por flag;
  - comparação de nomes de import sem `tolower`;
  - IOP rodando em lotes de ciclos;
  - `PS2X_IOP_LOWPRIO_THROTTLE`: threads de prioridade baixa que só ficam consultando um semáforo rodam a 1/16, em janelas que nunca passam do próximo evento conhecido.
- Perfil de PC do IOP: `PS2X_IOP_PCPROF=<segundos>`.

### EE: kernel, escalonador e recompilador
- **`SQRT.S` com o operando certo** (`ps2xRecomp/src/lib/fpu_translator.cpp`):
  - O EE codifica `SQRT.S fd, ft`, com o radicando em ft e o campo fs zerado. A base traduzia `sqrt(fs)`, ou seja, sempre `sqrt($f0)`.
  - No RenderWare, o `RwV3dNormalize` passava a usar |z| como comprimento. Todo vetor com z = 0 virava (0, 0, 0), a matriz do personagem perdia a rotação e o modelo colapsava num ponto, ficando invisível.
  - Na versão PAL, 101 das 336 `sqrt.s` tinham ft ≠ 0 e davam resultado errado.
  - O PS2Recomp oficial fez a mesma correção em 2026-11-24 (`ccc1655`, [ran-j/PS2Recomp#359](https://github.com/ran-j/PS2Recomp/pull/359)). Quem já está nessa versão não precisa deste trecho.
  - Teste novo em `ps2xTest/src/ps2_float_semantics_tests.cpp`. Ele não foi compilado aqui (`PS2X_BUILD_TEST=OFF`).
- COP0 `Count` acompanha os ciclos do EE.
- Relógio do EE adiantado até prazos vencidos de VBlank e alarmes (`PS2X_EE_REALTIME=0` desliga). O jogo
  espera o VBlank ativamente, e sem isso o VBlank chegava 9–19 vezes por segundo.
- Fila de eventos sem alocação e caminho rápido no escalonador.
- `dispatchGuestBranch`: a heurística "pc == entrada quer dizer que o stub retornou" é ignorada quando algum
  checkpoint cedeu a vez (corrige funções recursivas).
- Contextos novos (threads, handlers de interrupção, callback de VSync, alarmes) começam com VF0 = (0, 0, 0, 1).
- **MMI exatas** (`ps2xRuntime/include/ps2_mmi_exact.h` + `ps2xRecomp`): `PEXEW`, `PINTEH`, `PSUBUH` (com
  saturação), `PMULTH`, `PMFHL.LW/UW` e outras estavam com a semântica errada. O `PEXEW` errado, por exemplo,
  estragava as cores de material montadas com `PEXEW`+`PPACW`.
- Reserva de heap no topo para o runtime (`setRuntimeHeapTopReserve`), para que o `malloc` interno do
  runtime não pise no heap do jogo.

### GIF / PATH3
- `PS2X_PATH3_POLICY=1` (padrão): uma cadeia PATH3 mascarada é dividida nos limites de EOP, e cada
  `MSKPATH3 0` solta um pacote. O RenderWare envia várias texturas para o mesmo endereço da VRAM, uma por
  desenho.

### GS
- **Caminho rápido do rasterizador** (`gs_cpu_backend_fast.inl`): as mesmas contas na mesma ordem, com o
  estado decodificado uma vez por primitiva e amostrador especializado por formato. `PS2X_GS_FASTRAST=0`
  volta à referência.
- **GS numa thread com faixas paralelas** (`gs_threaded_backend.*`):
  - `PS2X_GS_THREAD=0` desliga a thread; `PS2X_GS_LANES=n` escolhe o número de faixas (padrão: metade das threads, no máximo 8);
  - footprints exatos de escrita/leitura por página;
  - acordar o worker em lote.
- Triângulos de área zero são descartados antes da fila, com o mesmo teste do rasterizador.
- Upload de texturas sem divisão por pixel.

### VU1
- Interpretador ~2× mais rápido, bit a bit igual ao original. Decodificação preguiçosa e cache por imagem
  de microcódigo.
- **Blocos compilados**: a infraestrutura para executar código C++ gerado por bloco (variantes por estado do
  pipeline, encadeamento, estado de saída preguiçoso). Ver "Blocos compilados do VU1".
- Gravação e dumps: `PS2X_VU1_RECORD=<arquivo>` (gravação para o gerador) e `PS2X_VU1_DUMP=<pasta>` (chamadas
  para o `tools/vu1replay`).

### VIF1
- Caminho rápido do `UNPACK` (sem máscara, MODE 0, CL ≥ WL, 32/16/8 bits). `PS2X_VIF_CHECK=1` roda os dois
  caminhos e acusa qualquer diferença: 0 em ~5,8 milhões de UNPACKs na versão PAL.

### Controles e diagnóstico
- HLE da `libpad`, com teclado e gamepad juntos, e roteiro de entrada `PS2X_PAD_SCRIPT="seg:BOTAO[+BOTAO][:ms],..."`.
- `PS2X_HOSTPROF=<s>`: profiler por amostragem, com `PS2X_HOSTPROF_LINES=1` e `PS2X_HOSTPROF_LINEDUMP=<arq>`.
- `PS2X_SCHED_STATS=1` mostra `flips/s` (quadros do jogo por segundo).
- `PS2X_WATCHDOG=1` mostra as threads do EE e do IOP a cada 5 s.
- `PS2X_GS_TRACE=<arq>` grava um trace para o `gsreplay`.
- Runner do PS2Recomp (`ps2xRuntime/src/main.cpp`): watchdog, roteiro de entrada e os overrides da
  versão PAL (`src/games/ghost_rider_sles54317.inl`). O runtime próprio do ZarathosRecomp não usa esse
  `main.cpp`. Os overrides PAL no formato de `runtime/src/` estão em outro PR.

## Validação
- **VU1:** os 3.000 hashes do `vu1replay` (memória de dados, registradores e pacotes PATH1 de 3.000 chamadas
  gravadas na fase) são idênticos aos do interpretador original. Aplicando só este patch (com o stub, tudo no
  interpretador), o hash total também bate: `7ac3023faf2e28dd`.
- **GS:** o `gsreplay --hash` (hash da VRAM inteira a cada quadro) é idêntico ao rasterizador original nos
  traces da fase (3.931 quadros) e do menu (1.540 quadros), com e sem thread e faixas.

## Blocos compilados do VU1

O `vu1_gen.inl` real é gerado a partir de uma gravação dos microprogramas do VU1 do próprio jogo. Por ser
derivado do jogo, não é versionado. O stub deste patch não tem blocos, então tudo roda no interpretador, com
os mesmos resultados e mais devagar. Para gerar o arquivo real:

1. rodar o jogo uma vez com `PS2X_VU1_RECORD=<arquivo>`;
2. `python tools/vu1gen/vu1gen.py <arquivo> tools/PS2Recomp/ps2xRuntime/src/lib/vu/vu1_gen.inl`;
3. recompilar o `ps2_runtime`.

Na versão PAL, com os blocos compilados, a fase foi de ~3 para ~17 fps (junto com as demais otimizações).
