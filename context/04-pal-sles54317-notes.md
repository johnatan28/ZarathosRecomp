# Notas da versão PAL (SLES-543.17) — port nativo independente

> Diário técnico de um port independente da versão **PAL/Europa `SLES-543.17`** do *Ghost Rider*, feito com o mesmo
> pipeline (Ghidra + ghidra-emotionengine-reloaded + PS2Recomp) e que chegou à gameplay da primeira fase.
> **Todos os endereços valem para `SLES-543.17`** (o NTSC-U `SLUS_213.06` tem endereços diferentes, mas o mesmo motor,
> então as causas e as correções do runtime se aplicam). As correções do runtime estão no PR de patches do PS2Recomp,
> os overrides da versão PAL no PR de `runtime/` e as ferramentas citadas no PR de `tools/`.
> Nada aqui contém arquivo do jogo nem código gerado; capturas de tela não foram incluídas.

Este documento reúne o que foi observado na ISO e o caminho proposto para transformar o jogo num executável nativo de Windows, sem emulador.

## 1. O que tem na ISO

| Item | Conteúdo | Situação num port nativo |
|---|---|---|
| `SLES_543.17` | Executável principal (ELF MIPS R5900, 4,9 MB, **sem símbolos**) | Precisa ser recompilado para x86-64 |
| `GR.ARC` (562 MB) | Arquivo "A2.0" com 1700 arquivos em zlib: níveis, TXD, áudio, XML, imagens | **Formato decifrado**, extrator pronto (`tools/grarc.py`) |
| `DATA/MOVIES/*.BIK` | Vídeos Bink 1, 640×512, 30 fps | **Já tocam nativamente** com FFmpeg (frame extraído em `samples/`) |
| `DATA/MUSIC/*.RWS` | Música em RenderWare Audio stream (PS-ADPCM) | Decodificável (formato conhecido, vgmstream já suporta) |
| `MODULES/*.IRX` | Módulos do IOP (som, controle, memory card, CD) | Substituir por implementações nativas (HLE) |

`SYSTEM.CNF`: `BOOT2 = cdrom0:\SLES_543.17;1`, `VMODE = PAL`.

## 2. Executável principal

- **Entrada:** `0x25B858`. Um único segmento carregado em `0x100000`, com 0x5050E4 bytes em memória.
- **Seções:** `.text` com 2,64 MiB (690.793 instruções), `.vutext` mais 10 overlays DVP (microcódigo do VU1), `.data` com 1,8 MB (inclui um `Embeded.arc`), `.rodata`, `.gcc_except_table` (C++ com exceções).
- **Funções:** cerca de 9.000 candidatas a início de função (5.636 alvos de `jal` e 7.495 prólogos `addiu sp,-N`).
- **Uso de instruções:**
  - 50.530 de FPU
  - 39.172 `LQ/SQ` de 128 bits
  - 1.431 MMI (SIMD inteiro)
  - cerca de 880 de VU0 em macro mode

  O VU0 aparece pouco, o que é bom para recompilar.
- **Acesso direto a hardware:** 356 páginas `0x1000xxxx` (DMA, VIF, GIF, timers), 35 `0x1200xxxx` (registradores privilegiados do GS) e 34 `0x1100xxxx` (memória do VU). Esses pontos precisam de *hooks* no runtime.
- **Syscalls:** 156 pontos de `syscall`, a ABI do kernel do EE.

### Middleware identificado pelas strings

- **RenderWare Graphics 3.7** (driver `sky2` do PS2), com stamp `0x1C020065` nos arquivos.
- **RenderWare Physics 3.7** (`//Physics/Rwp37Active/...`).
- **RenderWare Audio** (`RWA.IRX` e chunks `0x809`).
- **Sony SDK:** `libgraph 3000`, `libpad`, `libcdvd`, `libmc2`, `libdbc`, `sif`/`rpc`.
- **libjpeg 6** (Thomas G. Lane): usado para as páginas de quadrinhos em JPG dentro do `GR.ARC`.
- Motor próprio da **Climax** em C++ (classes como `CSceneObject` e `CStyledSceneObject`).

Isso é muito relevante. Já existe uma reimplementação aberta do RenderWare 3.x, a **librw**, que lê TXD e DFF *nativos de PS2* e renderiza em OpenGL ou D3D9. É a base usada no re3/reVC.

## 3. Formato do GR.ARC (decifrado)

```
0x00 'A2.0'   0x04 count   0x08 data_start   0x0C names_offset   0x10 names_size
0x14 entry[count] { u32 name_off; u32 data_off; u32 comp_size; u32 raw_size }
dados: streams zlib (78 DA), alinhados em 32 bytes. Nomes: strings no fim do arquivo.
```

Conteúdo por tipo:

- 266 `.txd` (310 MB de texturas)
- 841 `.jpg` (páginas de quadrinhos)
- 66 `.rws`
- 5 idiomas de áudio (`.eng/.fre/.ger/.ita/.spa`, chunks RWA)
- cerca de 100 níveis (`1_1`, `4B_3_B`, ...), que são streams RenderWare Studio com chunks `0x71C/0x716/0x704`
- XML de configuração (por exemplo `unlockables.xml`)

## 4. Caminho técnico proposto

"Nativo" aqui quer dizer que o código do jogo vira código x86-64 compilado, e o hardware do PS2 é substituído por implementações em C++ no próprio executável. Não existe a etapa de interpretar MIPS em tempo real, como faz o PCSX2.

**Fase 1: recompilação estática (o jogo inicia)**

1. Mapear as funções no Ghidra (com o plugin de MIPS R5900) e exportar os limites com `ExportPS2Functions.java` do PS2Recomp.
2. Rodar o **PS2Recomp** (`ps2xRecomp`) para gerar C++ a partir do ELF, cerca de 9.000 funções.
3. Fazer o *link* com o `ps2xRuntime` e implementar ou ajustar:
   - syscalls do kernel EE (threads, semáforos, `SifCallRpc`);
   - **CDVD → leitura direta da ISO** (`tools/iso9660.py` já mostra como);
   - **pads → SDL3/XInput**;
   - **memory card → arquivo local**;
   - **IRX do IOP → HLE** (RWA/libsd → áudio nativo, padman → SDL).

**Fase 2: gráficos (o maior trabalho)**

O RenderWare sky2 monta cadeias DMA → VIF1 → microcódigo do VU1 → GS. Há duas opções:

- **(A) Rápida.** Usar o GS e o VU1 de software/HLE do runtime e traduzir os pacotes GIF para Vulkan ou D3D11. Funciona, mas o próprio PS2Recomp avisa que hoje "Performance is very bad for VU and GS".
- **(B) Melhor resultado.** Identificar no binário as funções do RenderWare (por assinatura, comparando com binários do RW 3.7 que tenham símbolos) e trocá-las pela **librw** nativa. Dá resolução alta e widescreen de verdade, mas exige nomear centenas de funções do RW.

**Fase 3: áudio e vídeo**

- Bink tocado via libavcodec (já validado).
- RWS/PS-ADPCM decodificado e mandado para SDL/XAudio2.

**Fase 4: polimento**

60 fps, resolução arbitrária, mouse e teclado, saves.

## 5. Realidade de escopo

- Nenhuma ferramenta pública faz "ISO → .exe" automaticamente hoje. O PS2Recomp é experimental, não lista jogos funcionando, e tem GS e VU parciais.
- Fazer o jogo chegar ao menu exige semanas de depuração função por função. Deixá-lo jogável do início ao fim é um projeto de meses.
- **Falta toolchain nesta máquina:** não há compilador C++ (MSVC, clang ou gcc), nem CMake, nem Ghidra. O Java instalado é o 8, e o Ghidra precisa do 21.

## 6. Pipeline montado (2026-11-23)

| Etapa | Ferramenta | Resultado |
|---|---|---|
| Mapa de funções | Ghidra 12.2 + ghidra-emotionengine-reloaded 2.1.39 (headless) | 8.455 funções e 45.376 rótulos chamáveis → `recomp/ghostrider_functions.csv` |
| Funções do SDK | `ps2_analyzer` (base de símbolos SCE embutida) | 324 funções Sony/libc identificadas, 89 com implementação nativa |
| Funções perdidas | `tools/find_gap_functions.py` (varredura linear das lacunas) | +1.763 pontos de entrada (código só alcançado por vtables/callbacks) |
| MIPS → C++ | `ps2_recomp` | cerca de 55.500 funções C++, 0 instruções sem suporte, 0 erros |
| C++ → x86-64 | MSVC 14.44 (`/O2`, unity build) | `<trabalho>\build\ps2xRuntime\RelWithDebInfo\ps2EntryRunner.exe` (145 MB) |

Como reproduzir (v3):

1. Gerar o mapa no Ghidra headless: `ExportPS2Functions.java`.
2. Achar o código que o Ghidra não viu:
   ```
   python tools/find_gap_functions.py iso/SLES_543.17 recomp/ghostrider_functions.csv recomp/gap_functions.txt
   ```
3. Criar essas funções no próprio Ghidra (`tools/ghidra_scripts/CreateFunctions.java`), para que ele calcule os corpos corretamente, e reexportar o mapa (`ghostrider_functions_v3.csv`).
4. Juntar com os nomes do SDK:
   ```
   python tools/merge_config.py recomp/ghostrider_v3_ghidra.toml recomp/analyzer.toml recomp/ghostrider_v3.toml
   ```
   Depois, acrescentar como `entry_points` os endereços referenciados por dados que ficaram dentro de funções.
5. Recompilar, sincronizar e compilar:
   ```
   PS2Recomp/out/build/ps2xRecomp/Release/ps2_recomp.exe recomp/ghostrider_v3.toml
   python tools/sync_runner.py recomp/output_v3 PS2Recomp/ps2xRuntime
   cmake --build <trabalho>/build --config RelWithDebInfo --target ps2EntryRunner
   ```

### Diário do bring-up (boot)

| # | Sintoma | Causa | Correção |
|---|---|---|---|
| 1 | `missing-target JALR → 0x2C8080` | Função só chamada via vtable; o Ghidra nunca a desmontou | Varredura linear das lacunas → `entry_points` |
| 2 | Laço infinito em `0x269DD8` (contagem de lista ligada) | O heap interno do runtime (pacotes SIF, buffers do IOP) começava em `0x605100`, o mesmo início do `sbrk`/`malloc` do jogo. A sentinela da fila do loader (`0x5D4038`) era sobrescrita. | Reserva de 1 MiB no topo para o runtime; `EndOfHeap()` devolve o início da reserva. Override `src/games/ghost_rider_sles54317.inl` + `setRuntimeHeapTopReserve` em `game_overrides` |
| 3 | `missing-target … op=EE scheduler pc=0x2FB978` | A varredura linear cortava funções em retornos antecipados (`jr ra` no meio), e os pedaços ficavam sem pontos de retomada | As funções agora são criadas pelo Ghidra (`CreateFunctions.java`): 1.626 criadas, 137 absorvidas |

| 4 | Handshake de áudio expira (600 VSyncs) e a thread de envio é destruída | O `sceSifSendCmd` do EE não entregava o pacote ao IOP, e o `sifcmd:AddCmdHandler` do IOP era ignorado (o caminho EE→IOP não existia no PS2Recomp) | Registro dos handlers no `IopRpcBridge` e entrega síncrona em `deliverEeCommand`, passando por `IopEmulator`, `IopSubsystem` e `PS2IopTransport::deliverSifCommand` |
| 5 | Dados extras do `sceSifSendCmd` escritos na RAM do EE | A versão em `ps2_syscalls` copiava para a RDRAM e lia os argumentos 5 e 6 da pilha. Na ABI do EE eles vêm em `$t0`/`$t1`. | A versão em `ps2_syscalls` delega à versão em `ps2_stubs`, que usa `$t0`/`$t1` e escreve na RAM do IOP |
| 6 | A thread principal dorme depois do comando de áudio `0x32` | O protocolo RenderWare Audio (`RWA.IRX`, handler do cid 0 em `0x4AEAC`) responde aos comandos 1, 2, 0x11, 0x13, 0x15, 0x30, 0x2A, 0x38 e 0x3A, mas não ao `0x32` (criar a saída de áudio). A causa no IOP emulado ainda não foi encontrada. | **Áudio desligado (temporário):** o filtro `setEeSifSendCmdFilter` responde ao `0x32` com handle NULL (`0x33`). A rotina `0x36C3B0` segue seu próprio caminho de falha e o jogo continua sem som. `GR_AUDIO=1` religa o caminho real. |
| 8 | Laço infinito em `0x361B00` (`while (device->status() == 1)`) durante o carregamento | A flag "transferência para o IOP em andamento" (`0x5B1198`) nunca era limpa: o IOP de áudio, já travado, não confirmava os uploads de wave (cmd 7) | Modo "dispositivo de áudio nulo": a partir do `0x32`, todos os comandos RWA são respondidos no EE (7/8 → `0x0B`; família par `0x2A`–`0x46` → cmd+1 com valor 0). O cmd `0x14` é engolido e registrado. |
| — | **Primeira imagem** (tela de carregamento com a caveira em chamas) e depois a barra de progresso (corrente) avançando | Pipeline RenderWare `sky2` → DMA → VIF1 → VU1 → GS funcionando, com GS e VU1 em software | (captura local, não incluída) Restam defeitos de textura no fundo e lentidão (cerca de 7 fps apresentados). |
| — | **Primeiro menu:** seleção de idioma, com as bandeiras FR/ES/UK/DE/IT (cerca de 8 min de execução, com o carregamento lento) | — | (captura local, não incluída) Triângulos dourados grandes por cima são defeito de renderização (VU1/GS em software). |
| 9 | Fundo da tela de carregamento com blocos trocados, listrados e com lixo | O RenderWare manda as texturas do fundo numa única cadeia de DMA do GIF (PATH3), um pacote com EOP por textura, várias delas no mesmo endereço da VRAM. Antes de cada desenho, o VIF1 faz `MSKPATH3 0` (deixa passar uma textura) e `MSKPATH3 1`. O runtime guardava a cadeia inteira como um bloco só e soltava tudo de uma vez, então cada desenho via a última textura enviada para aquele endereço. | `PS2X_PATH3_POLICY=1` (padrão): a cadeia mascarada é dividida nos limites de EOP; cada `MSKPATH3 0` solta um pacote e `FLUSHA` sem máscara solta o resto (`ps2_memory.cpp`, `ps2_vif1_interpreter.cpp`). `=0` volta ao comportamento antigo. (captura local, não incluída) |
| 10 | Objeto 3D do menu "explodia" (W ~1e19, vértices presos em -1728/2367), cores de material erradas (magenta em vez de cinza) e título "LANGUAGE SELECTION" ausente | Erros nas instruções MMI do EE no PS2Recomp. A cor do material (VU1 `1019`/`1020`) é montada com `PEXEW`+`PPACW` (`FUN_002a6140`). `PEXEW` trocava pares de palavras vizinhas, e com isso o alfa virava o VIFcode `0x6C0103FB`, o verde virava 0 e o W de `1020` (peso de "morph") virava ~6e26. Também estavam errados: `PINTEH`, `PSUBUH` (sem saturação), `PMULTH` (somava os produtos) e `PMFHL.LW/UW` (ignoravam os bits 127:64 de HI/LO); fora de uso: `PEXCW`, `PEXEH`, `PEXCH`, `PROT3W`, `PINTH`. | `include/ps2_mmi_exact.h` com a semântica do manual. `tools/patch_mmi.py` reescreveu 242 ocorrências em 29 arquivos gerados (só esses lotes recompilam), e o gerador `ps2xRecomp` foi corrigido para emitir as versões novas. |
| — | Formas douradas nos menus | Aparecem também no menu principal (captura local, não incluída), então não são exclusivas da tela de idiomas. **Diagnóstico revisado (2026-11-25):** não são a malha do vídeo. O fundo Bink é desenhado em 6 blocos de raster 256×256 (`RwRasterRender`), e com o vídeo tocando as formas continuam. Elas pertencem a uma malha com o material dourado (203,165,50,128), a mesma das duas linhas separadoras: um único strip de 28 vértices. O microcódigo do VU1 tem clipper de verdade (`CLIP` ×3 → `FCAND 0x03FFFF` 4 ciclos depois → `FCOR 0xFDF7DF`), e os vértices em `-5`/`644.9`/`517` são saída desse clipper. `CLIP`, `FC*` e a latência das flags estão corretos no interpretador; o defeito está antes, na posição/transformação dessa malha (matriz calculada no EE). O histórico da investigação do Bink está em "Vídeo Bink do menu", na seção 6. | Em aberto. |
| 7 | `missing-target JALR → 0x259200` | Função folha (um `AddRef` de C++) referenciada só pela vtable em `0x4A8460`. O Ghidra não cria funções a partir de ponteiros em `.data`. | Todos os 7.069 ponteiros de código em `.data`/`.rodata`/`.sdata` foram passados ao `CreateFunctions.java`: 74 funções criadas, e 3.702 endereços internos viraram `entry_points` (mapa v4) |

Diagnóstico:

- `PS2X_WATCHDOG=1` imprime a cada 5 s:
  - as threads do EE;
  - um histograma do PC ao vivo;
  - as threads do IOP (estado, PC e espera).
- `PS2X_WATCH_LIST=<hex>` percorre uma lista ligada do jogo.
- `PS2X_DUMP_IOP=<arquivo>` despeja a RAM do IOP (2 MiB) aos 10 s, para abrir no Ghidra como MIPS:LE:32.
- `tools/irx_imports.py <irx>` lista as importações de um módulo do IOP.
- `PS2X_GS_TRACE=<arquivo>` grava tudo o que chega ao GS (pacotes GIF, uploads, registradores, apresentação de quadro) e marcadores de sincronização do VIF1/DMA (`MSKPATH3`, `FLUSH*`, `MSCAL`, `DIRECT`, kicks de DMA). Com isso dá para reproduzir os quadros fora do jogo:
  - `tools/gsreplay/build.bat` compila `gsreplay.exe`, que usa o próprio frontend e backend do GS do runtime;
  - `gsreplay <trace> <saida> --frames A-B | --every N | --draws F | --gif F | --tex F tbp tbw psm w h` gera BMPs, a lista de primitivas de um quadro e a sequência de pacotes;
  - `tools/gsreplay/trace_summary.py` (atividade por quadro) e `tools/gsreplay/trace_packets.py` (pacotes de um quadro com A+D e XYZ decodificados).
- `PS2X_VU1_DUMP=<pasta>` com `PS2X_VU1_DUMP_AFTER=<s>` e `PS2X_VU1_DUMP_COUNT=<n>` salva código, memória de dados e registradores do VU1 antes e depois de cada `MSCAL`/`MSCNT`. `tools/vudis.py` desmonta o microcódigo.

Para rodar, use `Jogar_GhostRider.bat`. O log fica em `<trabalho>\ultimo_log.txt`.

Controles no teclado (mapeamento do runtime; um controle Xbox ou compatível também funciona):

| PS2 | Teclado |
|---|---|
| Direcional | Setas ou WASD |
| X | X ou Espaço |
| Círculo | C ou Esc |
| Quadrado | Z |
| Triângulo | V |
| L1 / R1 | Q / E |
| L2 / R2 | Shift esquerdo / Shift direito |
| Start | Enter |
| Select | Tab |

F1 abre o painel de depuração.

Notas de ambiente:

- O Ghidra 12.2 exige Java 25.
- O download de FFmpeg feito pelo CMake falha no redirecionamento do GitHub. O zip foi baixado à parte para `<trabalho>\ffmpeg_dl`.

### Desempenho (2026-11-24)

Tempo até o menu de idiomas, medido com `tools/time_to_menu.ps1`, cujo marcador é o primeiro `BinkOpen`:

| Etapa | Até o menu | Causa / correção |
|---|---|---|
| Início | ~470 s | — |
| Log por palavra removido | (não medido isolado) | `PS2Memory::markModified` gravava uma linha de log por palavra copiada nas DMAs scratchpad→RAM, porque a faixa "de código" inclui `.data`. Eram ~600 KB/s em stdout e ~30% da thread do EE. |
| IOP em lotes + escalonador do IOP | 140,6 s | O EE contabiliza 8 ciclos por chamada de função, e cada contabilização rodava o IOP por 1–4 ciclos. Agora o IOP roda em lotes de 512 ciclos (`IopEmulator::runEeCycles`). `beginNextReady` faz uma passada só, e `cleanupDeadThreads` roda só se houver thread morta. |
| Fila de eventos do EE sem alocação | 109,4 s | `std::deque` trocado por dois vetores alternados em `processPendingEvents`. |
| Thread ociosa do RWA limitada | 71,1 s | A thread de streaming do `RWA.IRX` (prioridade 0x7E, laço em `0x2D570`) só gira num semáforo livre e consumia ~50% interpretando. Com o áudio nulo, o override liga `PS2X_IOP_LOWPRIO_THROTTLE=126`: threads de prioridade ≥ 0x7E rodam a 1/16. |
| Caminho rápido no escalonador | 41,5 s | `processPendingEvents` sai cedo sem evento, prazo vencido ou timer. O `GIF_STAT` só é tocado quando foi publicado. |
| Relógio do EE em tempo real | **~25 s** | O jogo espera ativamente pelo VBlank, quando o RenderWare dispara o DMA do quadro, e cada volta contava só ~8 ciclos. Por isso o VBlank chegava 9–19 vezes por segundo. Agora, se um prazo (VBlank/alarme) já passou no relógio real, o relógio do EE é adiantado até ele (`PS2X_EE_REALTIME=0` desliga). |

Resultado: o VBlank fica em ~54–60 por segundo. O menu rodava a ~15 quadros do jogo por segundo, medidos depois com o contador `flips/s` (trocas de DISPFB por VBlank). A estimativa anterior de ~20 contava apresentações do host, não quadros do jogo.

#### Rasterizador do GS (2026-11-24)

No menu, o GS em software ocupava **74%** da thread do EE. Com o desenho desligado (`PS2X_GS_NODRAW=1`), o menu roda a **60 fps** estáveis, então o jogo mira 60 e só o desenho segurava.

| Etapa | Menu (quadros do jogo/s) | O que mudou |
|---|---|---|
| Início | ~15 | Tudo na thread do EE, `/Ob1` |
| Caminho rápido + `/Ob2` + GS numa thread | 27–32 | O EE passou a esperar 53% do tempo pela fila do GS: o gargalo virou só a rasterização |
| Rasterização em 4 faixas de linhas | **53–60** | VBlank estável em 60 |

O que foi feito:
- **Caminho rápido do rasterizador** (`src/lib/gs/gs_cpu_backend_fast.inl`):
  - cada linha do triângulo percorre só um intervalo conservador de x, calculado com margem pelo erro de arredondamento;
  - o estado do pixel (teste alfa/Z, blend, formatos) é decodificado uma vez por primitiva;
  - framebuffer e Z são endereçados direto, com o swizzle feito uma vez por linha;
  - a CLUT é expandida numa paleta em cache;
  - `floor`/`ceil`/bilinear+`lround` passaram para SSE4.1 com o mesmo arredondamento.

  Todas as contas que chegam à VRAM são as mesmas expressões, na mesma ordem. No `gsreplay`, a rasterização do trace do menu caiu de 15,7 s para 8,8 s. `PS2X_GS_FASTRAST=0` volta ao caminho de referência.
- **`/Ob2`** em `ps2_runtime` e `ps2_iop`. O RelWithDebInfo usa `/Ob1`, que deixava `floor`, `std::min({…})`, `array::operator[]` etc. como chamadas. Só as bibliotecas recompilam, não os 55 mil arquivos gerados.
- **GS numa thread** (`GSThreadedBackend`):
  - desenhos, CLUT, uploads e `TEXFLUSH` entram numa fila executada em ordem;
  - leituras de VRAM (`ReadVram`, local→host, snapshot) esperam a fila;
  - a apresentação espera os comandos anteriores ao latch;
  - `FINISH` não espera, a menos que `PS2X_GS_THREAD_FINISH=1`;
  - `PS2X_GS_THREAD=0` desliga a thread.
- **Faixas de linhas** (`PS2X_GS_LANES=n`; o padrão é 1/3 das threads do host, no máximo 4):
  - a "faixa" `i` cuida das linhas y com `(y/8) % n == i`, e cada uma tem sua própria CLUT, paleta e cache de página de textura;
  - uma sequência de desenhos, cargas de CLUT e `TEXFLUSH` roda em todas as faixas, e cada pixel recebe as primitivas na mesma ordem;
  - a sequência é cortada (sincronização) quando:
    - um comando lê como textura/CLUT páginas que a sequência escreve (ou vice-versa);
    - há um upload ou escrita de VRAM;
    - dois desenhos escrevem as mesmas páginas com layouts de framebuffer diferentes.

**Validação:** `gsreplay --hash` grava um hash da VRAM inteira a cada quadro. O caminho rápido, a thread e as 4 faixas deram hashes **idênticos** ao rasterizador original nos 1540 quadros do trace `menu49` (carregamento + menu).

**Próximo gargalo:** no menu, nenhum. A 60 fps sobra folga no EE (o escalonador volta a girar esperando o VBlank). Em cenas 3D do jogo, o custo por pixel ainda é escalar; dá para vetorizar 4 pixels por vez se for preciso.

**Ferramentas:**
- `PS2X_HOSTPROF=<s>` (+ `PS2X_HOSTPROF_DELAY=<s>`): profiler por amostragem com tempo próprio, atribuição ao primeiro quadro do runtime e tempo inclusivo. Para ter nomes, linkar com `LINK=/DEBUG:FULL`. Com `PS2X_HOSTPROF_LINES=1`, lista as linhas de código mais quentes.
- `PS2X_SCHED_STATS=1`: voltas do escalonador, eventos e IRQs de timer por segundo, e `flips/s` (quadros do jogo por segundo). O `tools/time_to_menu.ps1` imprime esse número no fim.
- `PS2X_GS_NODRAW=1`: descarta as primitivas, para medir o teto do lado do EE.
- `gsreplay --hash <arq>` (hash da VRAM por quadro), `--time` (tempo de GS, separado da montagem da imagem de apresentação) e `--threaded` (thread + faixas, como no runtime).

### Vídeo Bink do menu (2026-11-25)

O vídeo de fogo do fundo do menu agora toca, decodificado pelo próprio código do jogo (Bink 1 da RAD, recompilado), com o I/O feito pelo módulo de IOP da RAD (`RAD_IOP_SIDE`, embutido no ELF em `0x5A4740`). Foram cinco defeitos em sequência, cada um escondido atrás do anterior:

| # | Sintoma | Causa | Correção |
|---|---|---|---|
| 1 | `sceSifAllocIopHeap` de 8 KiB falhava | Heap do IOP cheio (alocador que só avançava) | First-fit e heap a partir de `0xA0000` (registrado no diário acima) |
| 2 | EE em espera ativa em `0x290C08`, aguardando a flag de "pronto" `0x5D446C` | O carregador de IRX do IOP emulado chamava `start(argc, argv)` com `(tamanho dos argumentos, buffer cru)`. O `RAD_IOP_SIDE` exige `argc == 3` (nome, canal SIF, flag de áudio): devolvia "não residente" sem criar a thread que manda o comando "pronto" (tipo 3) | `ps2xIOP/src/emulator/iop_emulator.cpp` (`loadImage`) monta `argv` como o modload: `argv[0]` = caminho, uma string por NUL, array terminado em NULL. Vale para todos os módulos |
| 3 | `BinkOpen` parava depois de 2 blocos de 4 KiB | `isceSifSendCmd` (código do jogo em `0x39CF38`) chama `_sceSifSendCmd(cid, mode, pacote, tamanho, src, dst, tam)`, que o recompilador ligou ao HLE de `sceSifSendCmd`, cujos argumentos começam um registrador antes. O pacote virava o endereço `1` e o comando sumia, com retorno de sucesso. Todo comando enviado de dentro de um handler SIF se perdia | `ps2_stubs::sceSifSendCmdInternal` (reempacota os registradores) + override em `0x39CDC0` (`ghost_rider_sles54317.inl`) |
| 4 | O vídeo abria, mas só o 1º quadro era decodificado (`BinkWait` sempre mandava esperar) | O relógio da RAD (`0x2922A0`) lê o `Count` do COP0; o código gerado lê `ctx->cop0_count`, que nada atualizava | `EeScheduler`: o `Count` do contexto em execução acompanha o contador de ciclos do EE, que o escalonador mantém em tempo real |
| 5 | Depois de ~70–180 quadros a thread principal travava ou pulava para `0x5DCBE4` | Bug do despachante: se, depois da chamada, `ctx->pc` ainda é o endereço de entrada do alvo, `dispatchGuestBranch` supõe que um stub retornou e força o retorno. Na recursão `0x35D840` (lista de sons) → `0x36DB30` (grupo) → `0x35D840`, a chamada interna cedia num checkpoint com `pc = 0x35D840`; a externa "fingia" o retorno e o chamador seguia com o quadro de pilha da interna | `PS2Runtime::dispatchGuestBranch` só aplica a heurística se nenhum checkpoint cedeu durante a chamada (`EeScheduler::yieldSerial`). Bug genérico do runtime: afeta qualquer função recursiva que ceda na chamada a si mesma |

Estado:
- Ligado por padrão; `GR_BINK=0` desliga (o `BinkOpen` falha e o fundo fica preto).
- Menu com o vídeo a ~20–26 quadros do jogo por segundo. A decodificação do Bink em código MIPS recompilado (`FUN_0028c3b0`, `FUN_0028db98`, `FUN_002962a0` e vizinhas) ocupa cerca de metade da thread do EE. Saída mais promissora: decodificador nativo (o FFmpeg já decodifica esses arquivos).
- Sem travamentos em execuções de 60–85 s no menu.
- Depois de um tempo parado no menu, a tela passa ao vídeo em tela cheia, sem a interface (captura local, não incluída). Falta confirmar no PCSX2 se é o comportamento normal (modo de demonstração).
- Áudio do vídeo: mudo (dispositivo de áudio nulo).
- Imagem: captura local (não incluída). A diferença que resta para o PCSX2 são as formas douradas (ver o diário). Desde a seção seguinte, o jogo pula a tela de idiomas e o primeiro `BinkOpen` é o do menu principal (`FMVN.BIK`).

Ferramentas de diagnóstico criadas nessa investigação:
- `PS2X_SIF_TRACE_CID=<cid>`: todo comando SIF desse canal, nos dois sentidos, com as palavras do pacote.
- `PS2X_COUNT_CALLS=<hex>,...` (até 12): conta as chamadas a funções do jogo por trampolim; o watchdog imprime as contagens.
- `PS2X_WATCH_MEM=<hex>:<len>,@<hex>:<len>`: o watchdog despeja memória do EE (`@` segue o ponteiro guardado no endereço).
- `PS2X_WATCH_LIST=<hex>`: além dos primeiros nós, verifica a integridade da lista duplamente ligada inteira (e das sublistas dos grupos de som).
- `PS2X_WATCH_WORDS=<hex>:<n>`: watchpoint aproximado; compara até 8 palavras a cada checkpoint do EE e registra PC/RA quando mudam.
- Quando uma thread pula para um endereço sem código, o escalonador despeja os últimos 256 despachos (thread, profundidade de invocação, PC, SP, RA, antes e depois de cada execução). Ao fim de cada invocação (handler), avisa se o contexto da thread interrompida mudou.
- `tools/ghidra_dump.ps1 -Out <arquivo> <endereços…>`: decompila (Ghidra headless) as funções que contêm os endereços, com os chamadores.
- `tools/ghidra_scripts/DumpAll.java` + projeto `<trabalho>\ghidra_iop`: o IRX `RAD_IOP_SIDE` importado como MIPS32 LE e decompilado inteiro.

### Tela de idiomas pulada (2026-11-25)

Decisão do port: inglês fixo, sem a tela de seleção de idioma. O jogo vai direto ao menu principal, cerca de 25 s depois de abrir, sem precisar de controle (captura local, não incluída).

Como o jogo escolhe o idioma:
- O índice do idioma fica em `0x4A84EC` (0 = inglês).
- Na inicialização (`0x2464F8`), o jogo lê o idioma do sistema com o seu `sceScfGetLanguage` (`0x37B738`) e o converte sem recarregar textos. O código SCE 1 (inglês), e qualquer valor fora de 2–5, vira 0. O runtime já informa inglês nas configurações do sistema (OSD).
- Os textos (`Strings.*`) são carregados por `0x25A6A8` para o idioma atual, uma vez na inicialização e de novo quando o idioma muda.
- `LanguageSelectScreen::Enter` (`0x21F040`) consulta a flag "idioma já escolhido" (`0x3A67B0`, getter `0x1B7530`, começa em 0):
  - flag em 0: liga a flag e mostra as bandeiras;
  - flag ligada: a tela se pula e manda a mensagem de "próxima tela" definida nos dados do menu. É o caminho que o jogo usa quando o menu volta a essa tela na mesma sessão.
- Ao escolher uma bandeira, `LanguageSelectButton` (`0x21F1D8`) chama `0x25A800(idioma, 1)`, que grava o idioma e recarrega os textos, e avisa os componentes com `MSG_gLanguageChanged`.

Override em `src/games/ghost_rider_sles54317.inl`:
- `0x37B738` sempre devolve inglês (código SCE 1).
- O getter `0x1B7530` sempre devolve 1, então a tela também se pula na primeira visita. Os textos carregados na inicialização já são os do inglês, então não há o que recarregar.
- `GR_LANGSELECT=1` desliga os dois overrides e traz a tela de volta.

Resultado:
- O jogo chega ao menu principal (Main Menu: Load Game, Options, Extras, com "Accept") sem input. O `tools/time_to_menu.ps1` agora mede até o menu principal (o marcador, o primeiro `BinkOpen`, passa a ser o `FMVN.BIK`): 24,5 s, ~22 quadros do jogo por segundo com o vídeo.
- A tela de teste de 50/60 Hz (`FreqTestScreen`, registrada junto) não aparece nesse caminho.
- As formas douradas continuam no menu principal (ver o diário).
- O primeiro item do menu (destacado, com a moldura dourada) aparece sem texto. Ainda não sei se é o mesmo defeito das formas douradas.

### Controles (2026-11-25)

O controle funciona: gamepad ou teclado. Com ele (e com a entrada roteirizada usada nos testes), o jogo vai do menu principal à escolha de dificuldade, à tela de carregamento do capítulo "Arrival in Hell", ao vídeo de abertura e, pulando o vídeo com Start, à primeira fase (captura local (não incluída) a `12`). Para abrir o jogo: `JOGAR - Ghost Rider (nativo).bat`.

Por que não funcionava: o jogo tem a `libpad` 3.0.2 da SCE embutida (`0x3169E0`–`0x317708`), que fala por SIF RPC com o `PADMAN.IRX` e lê os quadros de estado que o padman grava por DMA na memória do EE. O IOP emulado roda o padman, mas não há hardware SIO2 por trás: os quadros ficam com o que o `scePadPortOpen` escreveu (estado 5, "executando comando"; pedido ocupado). O gerenciador de controle do jogo (`0x1C2690` configuração, `0x1C27E0` checagem por quadro, `0x1C4040` leitura) só lê os botões nos estados 6 (estável) ou 2.

Correção (`ghost_rider_sles54317.inl`): as funções da `libpad` que o jogo chama foram ligadas à emulação `scePad*` do runtime, que lê o controle do PC (`PSPadBackend`, raylib). `GR_PAD=0` volta à `libpad` original.

| Endereço | Função |
|---|---|
| `0x3169E0` | `scePadInit` |
| `0x316D90` | `scePadPortOpen` |
| `0x3170D0` | `scePadRead` |
| `0x317148` | `scePadGetState` |
| `0x3171C8` / `0x317280` | `scePadSetReqState` / `scePadGetReqState` |
| `0x3172E8` / `0x317420` | `scePadInfoMode` / `scePadSetMainMode` |
| `0x3174D8` / `0x3175A0` | `scePadSetActDirect` / `scePadSetActAlign` (vibração: ignorada) |
| `0x317698` | `scePadGetModVersion` |

Mapeamento (`ps2xRuntime/src/lib/ps2_pad.cpp`); gamepad e teclado valem ao mesmo tempo:
- Gamepad, no layout do PCSX2: botões de face pela posição (baixo = ✕, direita = ○, esquerda = □, cima = △), LB/RB = L1/R1, LT/RT = L2/R2, clique dos analógicos = L3/R3, Back = Select, Start = Start, os dois analógicos. Escala de 1,33 nos analógicos, como o `AxisScale` do perfil do PCSX2.
- Teclado: setas = direcional; WASD = analógico esquerdo; IJKL = analógico direito; X ou Espaço = ✕; C, Esc ou Backspace = ○; Z = □; V = △; Q/E = L1/R1; Shift esquerdo/direito = L2/R2; Ctrl esquerdo/direito = L3/R3; Enter = Start; Tab = Select.
- Esc não fecha mais a janela (`SetExitKey(KEY_NULL)` em `ps2_runtime.cpp`); para sair, feche a janela.

Dois defeitos achados no caminho:

| Sintoma | Causa | Correção |
|---|---|---|
| Depois de alguns segundos de menu, a imagem congelava; a thread principal girava em `0x3174D8` (`scePadSetActDirect`) | `bindAddressHandler` ligava o handler emulado cru. Os stubs que o recompilador gera (ex.: `WaitSema_0x39a1e0`) fazem `ctx->pc = $ra` antes de chamar a emulação; o handler cru deixava o `pc` na entrada. Como o checkpoint de `dispatchGuestBranch` roda depois de `ctx->pc = alvo`, uma thread pausada bem na chamada voltava na entrada e o escalonador chamava o handler de novo, para sempre | `game_overrides.cpp`: `resolveHandlerByName` devolve o handler embrulhado em `returnToCallerThen<>`, com a mesma forma dos stubs gerados |
| O vídeo de abertura (`FMV1N.BIK`, com som) congelava no primeiro quadro; ~97% do EE no mixador de áudio da RAD (`0x295030`/`0x295210`), chamado pelo tratador SIF do Bink (comando tipo 5, `0x2911E8`) | O módulo `RAD_IOP_SIDE` toca o som por `sceSdBlockTrans` em laço (AutoDMA) e pede mais 2 KiB ao EE a cada metade de buffer tocada. O IOP emulado concluía a DMA do SPU2 em ~2 ciclos por palavra (~27 µs por metade, em vez de ~10,7 ms): os pedidos chegavam umas 400× rápido demais | `ps2xIOP/src/emulator/core/iop_memory.cpp`: com o AutoDMA ligado no núcleo (registrador ADMAS, `0x1B0`), a DMA do SPU2 leva o tempo de reprodução: 768 ciclos do IOP por palavra (48 kHz, estéreo, 16 bits). Cópias comuns para a RAM do SPU2 continuam rápidas |

Entrada roteirizada, para testes sem ninguém no teclado: `PS2X_PAD_SCRIPT="32:DOWN,44:CROSS,130:LUP:3000"`. Cada evento é `segundos:entradas[:ms]`, com o tempo contado a partir do início e duração padrão de 200 ms; várias entradas se juntam com `+`. Nomes aceitos: `UP DOWN LEFT RIGHT CROSS CIRCLE SQUARE TRIANGLE L1 R1 L2 R2 L3 R3 START SELECT`, os analógicos no máximo (`LUP LDOWN LLEFT LRIGHT RUP RDOWN RLEFT RRIGHT`) e `NONE`. Enquanto um evento está ativo, ele substitui o controle do PC.

Estado e próximos defeitos:
- Menus a ~20–24 quadros do jogo por segundo. Vídeo de abertura a ~7, com 75% do EE esperando a DMA do VIF1/GIF. Primeira fase a ~1,7, com 94% do EE parado em `0x2F3ACC`, esperando a DMA do VIF1/GIF: o gargalo agora é o lado do VU1/GS (interpretador do VU1 e rasterizador em software), não o código do jogo.
- Na primeira fase aparecem o cenário e o HUD, mas o personagem não aparece nas capturas, e as bordas direita e inferior da imagem ficam magenta. (O personagem foi resolvido depois: ver "Personagem invisível: o SQRT.S lia o registrador errado".)
- O movimento com o analógico ainda não foi confirmado na jogabilidade: a 1,7 quadro por segundo, os testes não mostraram diferença.
- Nos menus, o item destacado aparece sem texto ("New Game", "Load Game", o item do meio da dificuldade).
- O teclado e o gamepad reais passam pelo mesmo caminho da entrada roteirizada (`scePadRead` → `readPadPortData`), mas só a entrada roteirizada foi exercitada nos testes.

### Desempenho na fase: interpretador do VU1 (2026-11-25)

Na primeira fase o jogo rodava a ~1,7 quadro por segundo. O perfil do host (`PS2X_HOSTPROF`, com `LINK=/DEBUG:FULL`) mostrou:
- a thread do GS e as faixas de rasterização ficam 81–95% do tempo ociosas: o GS não é o gargalo;
- a thread do EE passa 93% do tempo dentro de `VU1Interpreter::run`, chamado de forma síncrona quando o jogo escreve no registrador da DMA do VIF1 (`Store32` → `processPendingTransfers` → `processVIF1Data` → MSCAL/MSCNT);
- do lado do jogo, 94% das amostras ficam em `0x2F3ACC`, o laço que espera a DMA do VIF1/GIF terminar.

O interpretador do VU1 simula o VU1 ciclo a ciclo: filas de escrita atrasada de VF/VI/ACC, flags MAC/status/clip com latência de 4 ciclos, Q/P, stores e o XGKICK (PATH1) avançando um quadword a cada 2 ciclos, além do resultado "exato" de cada FMAC em `long double` para decidir overflow/underflow. Na fase são ~1.000 chamadas de microprograma por quadro, ~1.760 ciclos de VU1 cada (~1,76 milhão de ciclos por quadro).

Ferramenta nova: `tools/vu1replay` (`build.bat`). Reexecuta os dumps de `PS2X_VU1_DUMP` com o próprio interpretador do runtime, sem o jogo, mede o tempo e tira hash de tudo o que cada chamada produz (memória de dados, registradores, pacotes do PATH1). `--check` compara com o estado gravado no jogo e `--hash` grava um hash por chamada, para provar que uma otimização não muda nada. Dumps da fase: `<trabalho>\vu1dump_game` (3.000 chamadas, 1.867 delas MSCNT). O replay do código original reproduz o jogo exatamente: 0 diferenças.

Otimizações, todas com o mesmo hash do original nas 3.000 chamadas e 0 diferenças contra o jogo:

| Rodada | Mudança | µs por chamada |
|---|---|---|
| Base | — | 565 |
| 1 | `commitReadyPipelines` só varre as filas quando alguma entrada vence (`m_nextCommitCycle`); laços de 16 registradores VI viram iteração nos bits ligados; o par decodificado é usado por referência; `normalizeOperand`/`normalizeResult`/`applyDest`/`broadcast` inline no cabeçalho (eram chamadas entre arquivos); NOP de cima sai antes de normalizar 14 operandos | 407 |
| 2 | Máscaras de bits das entradas válidas de cada fila (o commit e a alocação só tocam posições ocupadas/livres, na mesma ordem); sem zerar structs a cada commit; o buffer de 64 KiB do XGKICK deixa de ser zerado a cada XGKICK e MSCAL; XGKICK copia 16 bytes de uma vez; normalização dos operandos com SSE | 299 |
| 3 | A operação de cada FMAC é decodificada uma vez por instrução (`FmacPlan`) e reaproveitada no resultado exato e no sticky, com as mesmas operações em `long double`, na mesma ordem e no mesmo modo de arredondamento | 281 |

Resultado: o interpretador ficou 2× mais rápido, com resultado bit a bit idêntico. Também tirei o `ps2_vu1.h` do `ps2_runtime.h` (os interpretadores do VU0/VU1 viraram `std::unique_ptr`): mudar o VU1 não recompila mais os 55 mil arquivos gerados.

No jogo (mesmo roteiro de entrada, mesma janela de perfil): a fase passou de ~1,5 para ~2,9 quadros por segundo. O VU1 ainda ocupa ~89% da thread do EE (~300 ms por quadro). A thread principal do GS trabalha ~115 ms por quadro, dos quais ~30 ms em `RasterLane::reset` e ~30 ms no controle das faixas (`vector::size`, `PageSet::addRange`): é o próximo teto (~8,7 fps) quando o VU1 ficar abaixo disso.

Próximo passo para chegar a uma taxa jogável: o VU1 precisa de ~11 ns por ciclo (hoje ~160 ns), ~15× mais. Não há mais um ponto quente dominante no interpretador; esse nível pede um recompilador do microcódigo do VU1 (como o microVU do PCSX2), que traduza os microprogramas do jogo (RenderWare `sky2`) com o pipeline resolvido em tempo de compilação, validado pelo `vu1replay`.

### Compilador de blocos do VU1 (2026-11-25)

O VU1 roda 13 microprogramas do RenderWare, e ~2.000 entradas de bloco cobrem quase tudo o que a fase executa. O compilador não recria o pipeline: ele grava como o interpretador de referência executou cada bloco e gera C++ que só calcula os valores.

1. **Gravação.** Com `PS2X_VU1_RECORD=<arquivo>`, o interpretador grava cada variante (bloco, estado do pipeline na entrada): os pares de instruções, o ciclo em que cada um foi emitido, os valores enfileirados, os commits (com as faixas que de fato chegam ao registrador) e o estado do pipeline na saída. O estado na entrada vira uma chave canônica (`PipeState` + hash do microprograma), e a mesma chave sempre se comporta igual.
2. **Geração.** `python tools/vu1gen/vu1gen.py <gravação> PS2Recomp/ps2xRuntime/src/lib/vu/vu1_gen.inl` gera uma função por variante, com toda a temporização fixa: commits viram atribuições no ciclo gravado e os valores pendentes na saída são devolvidos no formato canônico.
3. **Execução.** Na entrada de cada bloco, o `run()` procura a variante pela chave. Se acha, executa a função gerada e encadeia direto no bloco seguinte (cache de sucessores); se não acha, interpreta. `PS2X_VU1_COMPILED=0` desliga tudo. `PS2X_SCHED_STATS=1` mostra a cobertura a cada 5 s (`[vu1] compiled blocks / entries without variant / interpreted pairs`); na fase, mais de 99,9% dos blocos rodam compilados.

Primeira versão (as instruções ainda passavam pelo interpretador em "modo captura", só a temporização era compilada):

| Passo | µs por chamada (vu1replay) |
|---|---|
| Interpretador otimizado | 281 |
| Blocos compilados | 255 |
| + encadeamento de blocos | 152 |
| + FMAC por template | 138 |
| + FMAC em SIMD (resultado exato em double, mesmas flags) | 84 |

No jogo, a fase foi de ~2,9 para ~7,0–7,4 quadros por segundo.

Segunda versão (2026-11-25/26), cada passo com os 3.000 hashes do `vu1replay` idênticos:
- as instruções de baixo mais comuns (LQ/SQ/LQI/SQI/LQD/SQD, ILW/ISW, IADDIU/ISUBIU/IADD/ISUB/IADDI/IAND/IOR, desvios IBEQ/IBNE/IBxx/B, MOVE/MR32, FCAND/FCEQ/FCOR/FMAND) viram C++ direto, com a semântica copiada do `execLower`. Qualquer par cujos resultados gravados não batam com os esperados volta ao caminho genérico;
- os uppers que não são FMAC (MAX/MINI, ITOF/FTOI, ABS, CLIP) também. Sobram 439 de ~5.300 instruções de baixo e nenhum upper no interpretador;
- a contabilidade por par (ciclo, PC, desvio, VF0/VI0) só é emitida em volta de chamadas ao interpretador e de desvios;
- o cache de decodificação deixou de ser refeito inteiro a cada troca de microprograma (~39 por quadro): decodifica só o par usado, e o hash do programa (chave dos blocos) vem de um cache de programas já vistos, comparados byte a byte;
- caminho rápido das flags do FMAC: se o resultado em float de todas as faixas escritas tem expoente em [2, 253] (e, nos produto-somas, o produto arredondado também, e no máximo 2²⁰ vezes maior que o resultado), então |exato − resultado| < |resultado|/7. O valor exato fica normal, com o mesmo sinal, e as flags saem só dos bits de sinal, sem a conta em double. Nos outros casos, o caminho exato de antes.

Na mesma condição de máquina, o `vu1replay` foi de ~86 para ~62 µs por chamada (−28%).

### GS em faixas paralelas de verdade (2026-11-25)

Com o VU1 compilado, o GS virou o próximo teto (~100 ms de worker por quadro do jogo). O trace da fase (`<trabalho>\trace\game93.trace`, 3.931 quadros, do boot à fase) mostrou o motivo com `gsreplay --time-from 3500` e o profiler:
- 46% do tempo do worker ia para sprites de um efeito de tela cheia desenhados um a um, fora das faixas paralelas. O teste de conflito achava que eles liam o que escreviam: a textura com "region clamp" contava como 1024×1024 texels, e a escrita contava a tesoura inteira (512 linhas). Na prática, a textura fica na área do Z (página 320) e o quadro termina na página 319;
- 10% iam para montar os conjuntos de páginas, bit a bit.

Correções, todas com o hash da VRAM idêntico ao de referência em todos os quadros (game93 e menu49, com e sem faixas):
- o footprint de escrita é o retângulo que o rasterizador de fato visita (`LaneWriteRect`). O de leitura são os texels que a amostragem pode tocar, depois do wrap/clamp de cada eixo (`LaneTexelRect`); com STQ, o limite vale porque s/q interpolado é média ponderada das razões dos vértices;
- uma build de verificação do gsreplay (`/DGS_VERIFY_LANE_RECTS`) confere cada pixel escrito e cada texel lido contra o retângulo previsto: 46,7 milhões de primitivas e 0 fora;
- `PageSet::addRange` por palavra de 64 páginas; cada comando leva a máscara das faixas que tocam as linhas dele; uma faixa sem linhas do triângulo pula o setup; amostrador especializado por formato de textura.

Resultado no trace da fase: o worker do GS caiu de ~51 para ~31 ms por quadro apresentado. No jogo, o worker ficou ~49% ocupado (era ~79%) e as faixas ~33%. A thread do EE, ~100% ocupada, é o único gargalo agora. Numa CPU de 6 núcleos, mais faixas não escalam além dos núcleos físicos.

Ferramentas: `gsreplay --time-from F` (tempo só dos quadros ≥ F: envio, espera pelo worker e conversão para a tela) e `--prof-from F` (liga o `PS2X_HOSTPROF` no quadro F). A estatística das faixas é `/DGS_LANE_STATS` (só no gsreplay, com `PS2X_GS_STATS_FROM=<apresentações>`).

### Mais ganhos na thread do EE (2026-11-26)

Medição sem profiler, em A/B alternado com `tools/ab_gameplay.ps1` (o profiler pausa as threads ~1.000 vezes por segundo e derrubava o fps medido antes).

**VU1** (cada passo com os 3.000 hashes do `vu1replay` idênticos):
- o kernel do FMAC foi dividido: a parte comum (resultado e atalho das flags) é inline nos blocos, e o caminho exato fica numa função à parte (`fmacKernelExact<KIND, DEST>`);
- mais instruções de baixo viraram código direto: DIV (Q pelo slot do FDIV), MTIR, ILWR, XTOP/XITOP, JR, FCGET, WAITQ. Sobram 82 de ~5.300 no interpretador;
- o atalho das flags também aceita faixas cujo valor exato é zero sem arredondamento. São elas: ADD/SUB com resultado ±0 (a soma exata de floats normais nunca arredonda para zero), MUL com um fator zero, o w do OPMUL e produto-soma com fator zero (resultado = acumulador) ou com acumulador e produto zero. O sinal do zero segue a mesma regra do IEEE em float e em double. O contador de diagnóstico `/DVU1_COUNT_EXACT` mostra por que uma faixa caiu no caminho exato.

`vu1replay`: ~86 µs por chamada na primeira versão compilada → ~48 µs agora (−45%).

**IOP**:
- o perfil de PC do IOP (`PS2X_IOP_PCPROF=<segundos>`, que também mostra fatias, instruções e imports por segundo) mostrou que, na fase, metade das instruções do IOP está em lock/unlock de um mutex do `RTFSSIOP.IRX` (sistema de arquivos/stream do RenderWare). É uma thread de prioridade 0x7E que fica consultando uma fila de pedidos em laço (`WaitSema`/`SignalSema` num semáforo livre, ~73 mil imports por segundo); é a mesma thread que o throttle `PS2X_IOP_LOWPRIO_THROTTLE=126` já roda a 1/16;
- as leituras de RAM do IOP ficaram inline (eram duas chamadas de função por instrução), o DMA pendente virou checagem de flag e os nomes de biblioteca são comparados sem `tolower`;
- a thread com throttle passou a rodar em janelas de 16 fatias, que nunca passam do próximo evento conhecido, em vez de uma fatia de 16 instruções por vez: de ~145 mil para ~10,5 mil turnos por segundo, com a mesma proporção.

Resultado: o IOP caiu de ~18% para ~8% da thread do EE.

**Runtime**:
- o árbitro do GIF reaproveita os buffers dos pacotes já processados;
- as chains de DMA (vários MB de dados do VIF1 por disparo) reaproveitam o buffer em vez de crescer e liberar um `vector` novo a cada vez;
- o worker do GS é acordado a cada 256 comandos, ou no `Flush()` e antes de qualquer espera, e não mais a cada pacote. Os hashes do game93 e do menu49 continuam idênticos.

No jogo, em A/B alternado (fps na primeira fase):

| Versão | fps |
|---|---|
| GS corrigido + VU1 segunda versão (inicial) | 9,9 |
| + kernel separado, lowers, IOP inline, reaproveitamento de buffers | 11,0 |
| + atalho de zeros nas flags, janelas do throttle do IOP | 12,05 |

Situação da thread do EE na fase agora: VU1 ~70%, IOP ~8%, frontend do GS ~7% e o resto em código do jogo e VIF. Para 30 fps, o VU1 ainda precisa ficar ~3× mais rápido.

### Blocos do VU1: terceira a quinta versão do gerador (2026-11-26)

Achados com o profiler por linha de código (`PS2X_HOSTPROF=5 PS2X_HOSTPROF_LINES=1 PS2X_HOSTPROF_LINEDUMP=<arquivo>`, classificado com `tools/vu1gen/prof_classify.py`) e com a listagem em assembly do `ps2_vu1_core.cpp` (`tools/vu1gen/asm_vu1core.bat`, instruções por linha de fonte com `tools/vu1gen/asm_lines.py`). Cada passo manteve os 3.000 hashes do `vu1replay` idênticos.

- **v3**: cada bloco guarda a cópia normalizada dos registradores que os FMAC leem até o registrador ser escrito. O estado de saída passou a ser escrito campo a campo. Antes, um item temporário zerado era copiado por cima do destino, e as leituras largas e parcialmente sobrepostas quebravam o store forwarding: −39% sozinho. Os blocos ficaram sem o cookie do `/GS` (`__declspec(safebuffers)`).
- **v4**: o `fmacKernel` devolve o próprio resultado já normalizado. No caminho rápido é o valor gravado. No caminho exato é o `vuNormalize4` dele, porque um produto-soma que se cancela perto de FLT_MIN pode deixar um subnormal no registrador. Gravar um valor que já sai normalizado (FMAC, ITOF, MAX/MINI, ABS) atualiza a cópia em vez de descartá-la: as normalizações no código caíram de 4.938 para 3.693.
- **v5**: tudo é escrito 16 bytes por vez: commits de VF/ACC/memória, LQ/MOVE/MR32, a mescla das faixas dos uppers inline (and/andnot/or com a máscara do DEST) e as cópias de e para o estado de saída. No bloco mais quente, uma única cópia faixa a faixa para o estado de saída custava 45 instruções. O FTOI faz as 4 faixas de uma vez. É exato: vezes uma escala potência de dois é exato em float, um estouro vira FLT_MAX ou inf, que também é ≥ 2³¹, não existe float em [2³¹ − 1, 2³¹), e `cvttps` trunca e dá 0x80000000 fora da faixa, que vira INT_MAX para os positivos. O bloco escreve só os valores do estado de saída (o que o próximo bloco e o `restorePipeState` leem). A estrutura, constante por variante, ficou em `ex_<chave>()`, que o despachante chama só quando o sucessor não está no cache e no fim da cadeia. O endereço de origem do XGKICK usa máscara em vez de `%` (a memória do VU1 tem 16 KB).

| Versão | µs por chamada (vu1replay) |
|---|---|
| v2 (a do jogo até aqui) | 47,7 |
| v3 | 28,9 |
| v4 | 28,0 |
| v5 | 20,6 |

No jogo (A/B alternado na primeira fase):

| Versão | fps (base na mesma sessão) |
|---|---|
| v4 | 16,0 (13,2) |
| v5 | 16,3 (13,4) |

A v5 cortou 27% do tempo do VU1 no `vu1replay`, mas rendeu só ~2% sobre a v4 no jogo: o VU1 deixou de ser o único limite da thread do EE.

### O GS voltou a ser o limite (2026-11-26)

Perfil na fase com a v5 (`PS2X_HOSTPROF` a partir de 120 s):
- a thread do EE fica 25% do tempo esperando dentro de `GSThreadedBackend::enqueue`: a fila do GS enche. O VU1 tem 43% inclusivo, mas 33% disso é o XGKICK entregando pacotes ao GS (com a espera); o trabalho do VU1 em si é ~10%;
- o worker do GS está ~90% ocupado e as 3 threads de faixa ~67%.

No `gsreplay` (game93 a partir do quadro 3500), o worker leva 27,3 ms por quadro com 4 faixas, 24,2 com 6 e 23,1 com 8. A build `/DGS_LANE_STATS` mostra:
- 87% do tempo do worker em trechos paralelos, com cada faixa ocupada 84–88% deles;
- uploads de textura em série: ~2,4 ms por quadro;
- ~5,7 milhões de pixels por quadro (~17 telas de sobreposição).

Na rasterização pesam a leitura de texel (tabela de páginas e swizzle, 4 por pixel no bilinear de texturas T4 com paleta), a escrita do pixel (teste de alfa, leitura do framebuffer, blending) e as baricêntricas.

O padrão de faixas passou de min(4, threads/3) para min(8, threads/2), o que dá 6 numa CPU de 12 threads: **16,15 → 17,31 fps** (+7%, A/B alternado do mesmo executável com `-EnvA PS2X_GS_LANES=4 -EnvB PS2X_GS_LANES=6`). Os 3.931 hashes do game93 continuam idênticos com 6 faixas.

### VU1 v6/v7, VIF1 e o GS (2026-11-26 a 29)

**VU1 v6/v7** (3.000 hashes do `vu1replay` idênticos em cada passo):
- o avanço do XGKICK (PATH1) é aplicado em lote. Dentro de um bloco a transferência só lê a memória do VU, então os passos devidos são aplicados de uma vez, com `progressXgkickCycles(n)` (igual a n chamadas de `progressXgkick`). Isso acontece logo antes de cada store na memória do VU, antes de qualquer chamada ao interpretador e no fim do bloco. Os 5.891 pontos inline por ciclo viraram 1.491 chamadas;
- SQRT e RSQRT compilados inline como o DIV (sobram 7 chamadas a `execLower`);
- `__restrict` no ponteiro da memória do VU e o resultado do OPMULA/OPMSUB gravado numa store só de 16 bytes.
- O tempo ficou em ~19,3 µs por chamada (era 20,6 na v5).

**VIF1**: o UNPACK ganhou um caminho rápido para o caso comum (sem máscara, MODE 0, CL ≥ WL, componentes de 32/16/8 bits), sem divisões nem laço de máscara por vetor. Validado no jogo com `PS2X_VIF_CHECK=1`: 0 diferenças em ~5,8 milhões de UNPACKs. Na thread do EE, o VIF caiu de 8,4% para 0,8%.

**Perfil depois disso** (6 faixas): a thread do EE fica ~80% ocupada (VU1 40%) e 20% esperando no `enqueue` com a fila do GS cheia; o worker do GS fica ~82% ocupado. O tempo serial do worker se divide assim:
- footprints de página: ~14%;
- uploads de textura: ~10%;
- desenhos em série: ~5%;
- espera pelas faixas: ~16%.

Nos trechos paralelos, a perda de ~0,2 ms por trecho é desequilíbrio entre faixas: as que dividem núcleo físico (SMT) com outras threads ocupadas terminam por último. Esperar girando (`PS2X_GS_LANE_SPIN`) não mudou nada mensurável e ficou desligado.

**Uploads**: o `UploadImage` escolhe o formato e a função de escrita uma vez por chamada e anda x/y com contadores (antes eram divisão e módulo por pixel), com as mesmas escritas na mesma ordem. Ganho de 10% no tempo de upload; o resto é o endereçamento entrelaçado da VRAM por pixel.

**Triângulos de área zero**: o log de desenhos do `gsreplay --draws 3800` (agrupado com `tools/gsreplay/draw_mix.py`) mostrou que **12.501 de 14.768 primitivas (85%) têm área zero**. Todas as ~9 mil desenhadas num alvo de 128×128 (`fbp=504 fbw=2`) têm os três vértices no mesmo ponto (64,64), e ~65% das da tela principal também estão colapsadas. Isso é forte suspeita da causa do personagem invisível: algum conjunto de modelos é transformado para um ponto só. (Resolvido: ver "Personagem invisível: o SQRT.S lia o registrador errado", abaixo.)

Enquanto isso, o `GSThreadedBackend::Submit` descarta esses triângulos com o mesmo teste do rasterizador (dobro da área com sinal < 0,001, mesma expressão em float; o `DrawTriangle` e o `DrawTriangleReference` retornam antes de tocar em qualquer coisa). Os hashes do game93 e do menu49 continuam idênticos, e o custo de montar e enfileirar comandos caiu ~40% no `gsreplay`.

Numa das rodadas, o executável travou no boot (EE parado esperando algo, ~1.000 voltas por segundo do escalonador, sem nenhuma chamada do VU1 ainda). A rodada seguinte do mesmo executável foi normal, e nesse trecho não roda nenhum bloco compilado. É um travamento ocasional que já existia (já tinha aparecido antes numa primeira rodada) e que ainda precisa ser investigado.

### Personagem invisível: o SQRT.S lia o registrador errado (2026-11-29)

**Sintoma:** na fase, o personagem não aparecia, e o HUD também não. 85% das primitivas da fase tinham área zero (ver "Triângulos de área zero" acima). No menu principal havia as "formas douradas".

**Caminho até a causa:**
1. O VU1 estava certo.
   - O microprograma de skinning (entrada `0x000`; o par 1 é `LQ.xyw vf28, 0x3F0`, palavra baixa `0x01BC03F0`) carrega a matriz mundo-visão-projeção das qwords **1008–1011**.
   - Em `vu1dump_game`, 1.096 das 1.121 matrizes desse programa estão completas. As do personagem chegam com as linhas 0–2 zeradas (`000X`, 16 chamadas) ou só com a linha 1 (`0X0X`, 9 chamadas).
   - Os vértices colapsam na projeção da translação, (2048; 2048) e (2047,9; 2177,8): o centro da tela e ~130 px abaixo dele, onde fica o personagem.
2. A linha 1 do caso `0X0X` é idêntica à linha 1 da matriz da câmera. Logo, a matriz do objeto era `right = 0, up = (0,1,0), at = 0` mais a posição.
3. Num retrato da RAM do EE, tirado no MSCAL com a matriz ruim, há em `0x01526190` uma matriz exatamente assim, com posição (−48; 0,01; −19), a do personagem.
4. O `RwV3dNormalize` do RenderWare (`0x2E5C78`):
   - soma x²+y²+z² em `$f1` e executa `sqrt.s $f1, $f1` (`0x46010044`);
   - o código gerado era `f[1] = FPU_SQRT_S(f[0])`, e nesse ponto `$f0` vale z²;
   - o "comprimento" virava |z|, e todo vetor com z = 0 (como `right = (1,0,0)`) era normalizado para (0,0,0);
   - daí `right = 0` e `at = right × up = 0`. Quando o `up` também passa pela normalização, a rotação zera inteira.

**Causa:** no EE, `SQRT.S fd, ft` tem o radicando no campo **ft** (bits 20..16), e o campo fs fica 0.
- Fontes: manual do EE Core, a entrada do binutils para o EE (`"D,T"`) e o PCSX2, que lê Ft.
- O PS2Recomp usava fs, ou seja, sempre calculava `sqrt($f0)`.
- O código gerado tem 336 `sqrt.s`. Em 235, ft = 0 e o bug não tem efeito. As **101 com ft ≠ 0**, em 64 funções, davam resultado errado.
- Entre elas estão o `sqrtf` do jogo (`0x2936A0`), o `RwV3dNormalize` e outras funções de vetor e matriz do RW (0x2D–0x2E) e do jogo.
- Nenhuma tem fs ≠ 0: o compilador do jogo sempre usa a forma com ft.

**Correção:**
- Gerador: `ps2xRecomp/src/lib/fpu_translator.cpp` passou a usar ft.
- O PS2Recomp oficial fez a mesma correção no `main` em 2026-11-24 (commit `ccc1655`, PR ran-j/PS2Recomp#359). A base `e563698` (2026-10-22) usada aqui ainda tem o bug, e qualquer clone do PS2Recomp anterior a essa data também tem.
- Teste: em `ps2xTest/src/ps2_float_semantics_tests.cpp`, SQRT.S com fd = 2, fs = 0 e ft = 4 deve gerar `FPU_SQRT_S(ctx->f[4])`. O ps2xTest não é compilado nesta árvore (`PS2X_BUILD_TEST=OFF`).
- Código já gerado: `tools/patch_fpu_sqrt.py`, aplicado em `ps2xRuntime/src/runner` e em `recomp/output_v4`.
  - Fez 180 trocas em 140 arquivos (as 101 instruções, repetidas em funções sobrepostas).
  - Conferência: o gerador corrigido, rodado numa pasta temporária, produz as mesmas 607 linhas de `FPU_SQRT_S` (por arquivo e endereço) que o `output_v4` corrigido e o runner.
  - Só 103 lotes unity recompilaram: 14,6 min.

**Resultado:**
- Na fase, o personagem aparece, e o HUD (vida e contador) voltou. No menu principal, as formas douradas sumiram e o fundo 3D aparece.
- Uma contagem temporária no MSCAL achou 6 matrizes degeneradas em 262.144 chamadas de skinning, todas no mesmo instante (dois objetos a ~30 unidades da câmera, 3 malhas cada). Antes eram ~25 por quadro, ~2,4% das chamadas.
- Novo dump (`vu1dump_sqrtfix`, 2.657 chamadas a partir de 125 s):
  - 1.008 de 1.008 matrizes completas;
  - os pontos de colapso (2048; 2048) e (2047,9; 2177,8), que juntavam ~48 mil triângulos no dump antigo, sumiram;
  - os triângulos de área zero que sobram ficam espalhados, no máximo ~80 por ponto;
  - `vu1replay --check` nesse dump: 0 diferenças de dados e de estado.
- A fase roda a 15,8–16,4 fps, agora desenhando o personagem e o HUD. A rodada anterior, sem os dois, deu 17,0–17,4 fps.
- O código de VU1 e de GS não mudou, então os hashes do `vu1replay` e do `gsreplay` não são afetados.
- Continuam abertos (não têm relação com esta correção): as bordas magenta à direita e embaixo, e o item destacado do menu sem texto.

**Descartados no caminho:**
- o limite de 4.096 ciclos do VU0 (o aviso `[vu0] ... cut by the 4096-cycle budget` ficou no `ps2_runtime.cpp`);
- o VF0 nas threads: foi corrigido assim mesmo, com `initVu0Constants` em `EeScheduler.cpp` (VF0 = (0,0,0,1) nos contextos novos);
- a tradução das macros do VU0 e as transferências COP2;
- seno e cosseno: `0x2933D8` e `0x2936C8` só montam tabelas de FFT de áudio;
- o VIF0.

## 7. Ferramentas criadas (`tools/`)

- `iso9660.py`: lista e lê arquivos direto da ISO, sem extrair.
- `grarc.py`: lista e extrai o `GR.ARC` (`python tools/grarc.py <iso> x <saida> [filtro]`).
- `elfinfo.py`: cabeçalhos, segmentos e seções do ELF.
- `mipsscan.py`: censo do código R5900 (funções, SIMD, VU0, hardware).
- `strings.py`: strings com offset.
- `vu1replay/`: replay offline das chamadas do VU1 gravadas com `PS2X_VU1_DUMP` (tempo, ciclos de VU1, hash por chamada, `--check` contra o jogo). Ver "Desempenho na fase" na seção 6.
- `vu1gen/vu1gen.py`: gera os blocos compilados do VU1 (`vu1_gen.inl`) a partir de uma gravação `PS2X_VU1_RECORD`. Ver "Compilador de blocos do VU1".
- `vu1gen/prof_classify.py` e `vu1gen/prof_norm_origin.py`: agrupam um `PS2X_HOSTPROF_LINEDUMP` por tipo de código gerado (kernel, normalização, commits, estado de saída...) e as normalizações pela origem do valor. `vu1gen/asm_vu1core.bat` gera a listagem em assembly do `ps2_vu1_core.cpp` com os blocos, e `vu1gen/asm_lines.py <listagem> <função>` conta as instruções por linha de fonte.
- `vu1replay/build_variant.bat <ps2_vu1_core.cpp> <pasta>`: build do vu1replay a partir de outra cópia do núcleo, para comparar versões.
- `vu1replay --packets <arquivo>` grava cada pacote PATH1 da primeira passada (`[chamada][pc inicial][tamanho][bytes]`), e `vu1replay/packet_mix.py <arquivo>` conta os triângulos de área zero por pc inicial do microprograma e por chamada, com os pontos onde eles colapsam.
- `patch_fpu_sqrt.py <pasta|arquivo>`: corrige o `SQRT.S` no código já gerado (radicando em ft, não em fs), conferindo cada linha com a palavra da instrução no comentário. É idempotente. Ver "Personagem invisível" na seção 6.
- `gsreplay/draw_mix.py draws_F.txt`: soma aproximada dos pixels de um quadro (`gsreplay --draws F`) por tipo de primitiva e estado de desenho.
- `prof_threads.py <linedump>`: divide o tempo de cada thread ocupada do jogo por categoria (espera, VU1, rasterização e frontend do GS, VIF, IOP, código do jogo, runtime), a partir de um `PS2X_HOSTPROF_LINEDUMP`.
- `PS2X_VIF_CHECK=1` (runtime): cada UNPACK que cai no caminho rápido do VIF1 também roda no laço genérico sobre uma cópia da memória do VU1; qualquer diferença aparece como `[vif-check] ... differs` (e o resultado genérico é usado).
- `gsreplay/`: replay offline de um trace do GS (`PS2X_GS_TRACE`) com o próprio GS do runtime: BMP de quadros, lista de primitivas, hash da VRAM por quadro (`--hash`), tempo (`--time`, `--time-from`) e faixas paralelas (`--threaded`).
- `ab_gameplay.ps1`: compara dois executáveis na primeira fase, alternando A, B, A, B com o mesmo roteiro de entrada, e mostra o fps de cada rodada (`-ExeA`, `-ExeB`, `-Rounds`). `-EnvA`/`-EnvB "NOME=VALOR;..."` definem variáveis de ambiente só para um dos lados, para comparar opções do mesmo executável. Rodadas que travam no boot (0 fps em todas as janelas) ficam fora da média. O `time_to_menu.ps1` aceita `-Exe` para rodar outro executável.

Saídas: `gr_arc_list.txt` (os 1700 arquivos), `strings_main.txt`, `samples/`.
