# Ferramentas (`tools/`)

Pasta reservada para ferramentas externas usadas no pipeline (como o clone local do `PS2Recomp`) e scripts de automação do projeto.

## Ferramentas do port PAL (`SLES-543.17`)

Ferramentas escritas no port independente da versão PAL (ver `context/04-pal-sles54317-notes.md`). Nenhuma
contém dados do jogo: todas leem a sua cópia local, ou dumps e traces gravados por você.

As ferramentas em C++ (`vu1replay`, `gsreplay`) compilam a partir dos fontes do próprio runtime e precisam do
PS2Recomp com os patches de `patches/ps2recomp/`. Os `.bat`:
- procuram o PS2Recomp em `tools/PS2Recomp` (ou na variável `PS2RECOMP_DIR`);
- gravam em `build/<ferramenta>` (ou na variável `OUT`).

### Replays offline (validação bit a bit e medição)
- `vu1replay/`: reexecuta as chamadas do VU1 gravadas com `PS2X_VU1_DUMP=<pasta>`
  (`PS2X_VU1_DUMP_AFTER=<s>`, `PS2X_VU1_DUMP_COUNT=<n>`) com o interpretador do runtime, sem o jogo.
  - `--hash` grava um hash por chamada (memória, registradores, pacotes PATH1), para provar que uma
    mudança não altera nada;
  - `--check` compara com o estado gravado no jogo;
  - `--repeat` mede tempo;
  - `--packets <arq>` salva os pacotes PATH1, e `packet_mix.py` conta os triângulos de área zero por
    microprograma;
  - `build_variant.bat <ps2_vu1_core.cpp> <pasta>` compila com outra cópia do núcleo (A/B).
- `gsreplay/`: reproduz um trace do GS (`PS2X_GS_TRACE=<arq>`) com o frontend e o backend do runtime.
  - BMP de quadros (`--frames A-B`, `--every N`) e lista de primitivas (`--draws F`, resumida por `draw_mix.py`);
  - hash da VRAM por quadro (`--hash`), tempo (`--time`, `--time-from F`) e thread + faixas (`--threaded`);
  - `trace_summary.py` / `trace_packets.py` resumem o trace e decodificam os pacotes de um quadro.

### Compilador de blocos do VU1
- `vu1gen/vu1gen.py <gravação> <vu1_gen.inl>`: gera os blocos compilados a partir de uma gravação
  `PS2X_VU1_RECORD=<arq>` dos microprogramas do jogo. O resultado é derivado do jogo e não deve ser
  versionado.
- `vu1gen/prof_classify.py` e `vu1gen/prof_norm_origin.py`: agrupam um `PS2X_HOSTPROF_LINEDUMP` por tipo de
  código gerado.
- `vu1gen/asm_vu1core.bat` gera a listagem em assembly, e `vu1gen/asm_lines.py <listagem> <função>` conta as
  instruções por linha de fonte.

### Medição no jogo
- `time_to_menu.ps1`: roda o runner até o primeiro `BinkOpen` (menu) e mais `-ExtraSeconds`, com logs e
  quadros em `-WorkDir`. Com `PS2X_SCHED_STATS=1`, mostra os `flips/s` (quadros do jogo por segundo).
- `ab_gameplay.ps1 -ExeA ... -ExeB ...`: A/B alternado na primeira fase, com o mesmo roteiro de entrada
  (`PS2X_PAD_SCRIPT`). `-EnvA`/`-EnvB` definem variáveis só para um dos lados, e rodadas que travam no boot
  ficam fora da média.
- `prof_threads.py <linedump>`: tempo de cada thread do jogo por categoria (VU1, GS, VIF, IOP, código do
  jogo, espera).
- `pcsx2_reference.ps1 -Iso <iso> -Pcsx2Exe <pcsx2-qt.exe>`: captura imagens de referência no PCSX2.

### Engenharia reversa
- `find_gap_functions.py`: acha funções que o Ghidra não viu, varrendo as lacunas do `.text`.
- `merge_config.py`: junta o `.toml` do Ghidra com o do `ps2_analyzer` (nomes do SDK).
- `sync_runner.py`: copia para o runner do PS2Recomp só os arquivos gerados que mudaram.
- `patch_mmi.py`: reescreve código já gerado para usar as MMI exatas (`ps2_mmi_exact.h`).
- `patch_fpu_sqrt.py <pasta|arquivo> [...]`: corrige o `SQRT.S` no código já gerado por um PS2Recomp anterior
  a 2026-11-24. Esse PS2Recomp traduz `sqrt(fs)` em vez de `sqrt(ft)`, o que faz o `RwV3dNormalize` zerar
  vetores e deixa o personagem invisível. Cada `FPU_SQRT_S(...)` é conferido com a palavra da instrução no
  comentário acima dele. O script é idempotente e só regrava os arquivos que mudam.
- `trace_entry.py`: põe um trace de entrada em funções geradas.
- `mipsscan.py`, `elfinfo.py`, `find_refs.py` (pares `lui`/`addiu` que montam um endereço) e `strings.py`.
- `vudis.py`: desmontador do microcódigo do VU.
- `irx_imports.py`: importações de um módulo do IOP.
- `iso9660.py`: lê arquivos direto da ISO.
- `grarc.py`: lê o arquivo `GR.ARC` / `Embeded.arc` (formato `A2.0`).
- `ghidra_dump.ps1` + `re/scripts/DumpFunc.java` / `DumpAll.java`: decompilação headless.
- `re/scripts/CreateFunctions.java`: cria no próprio Ghidra as funções achadas por varredura.
