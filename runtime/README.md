# Runtime (`runtime/`)

Esta pasta receberá o código C/C++ da camada de runtime e stubs HLE específicos do *Ghost Rider* (PS2) que se integram ao runtime base do `PS2Recomp` (Fase 4 em diante).

## Versão PAL (`SLES-543.17`)

`src/ghostrider_overrides_sles54317.cpp` é o módulo de overrides da versão europeia. Ele se registra para
`SLES_543.17` (entrada `0x0025B858`) e não interfere no NTSC-U: só o módulo cujo ELF bate é aplicado.

Pré-requisito: o PS2Recomp com os patches de `patches/ps2recomp/`. O módulo usa:
- a entrega SIF EE→IOP;
- `setRuntimeHeapTopReserve` e `setEeSifSendCmdFilter`;
- `bindAddressHandler`;
- o HLE da `libpad`.

Para montar:

```powershell
# 1. PS2Recomp com os patches (ver patches/ps2recomp/README.md), compilado em Release
# 2. ELF da sua cópia PAL em game/SLES_543.17
.\tools\PS2Recomp\b\ps2xRecomp\Release\ps2_recomp.exe re\ghostrider_pal.toml
cmake -S . -B build -DGHOSTCOMP_DEFAULT_ELF=game/SLES_543.17
cmake --build build --config Release --parallel
```

`re/ghostrider_pal.toml` e `re/ghostrider_pal_functions.csv` são a configuração e o mapa de funções da versão PAL:
- limites de função do Ghidra;
- funções achadas por varredura das lacunas e criadas no próprio Ghidra;
- 3.702 pontos de entrada referenciados por dados (vtables, callbacks);
- nomes do SDK vindos do `ps2_analyzer`.

O que o módulo faz:

| Override | Endereço (PAL) | Motivo |
|---|---|---|
| Reserva de 1 MiB no topo do heap para o runtime | — | O heap interno do runtime começava no `_end` do jogo (`0x6050E4`) e corrompia as primeiras alocações. A sentinela da fila do loader (`0x5D4038`) era sobrescrita, o que dava laço infinito em `0x269DD8` |
| "Dispositivo de áudio nulo" (filtro de `sceSifSendCmd`) | protocolo RWA, cid 0 | O comando `0x32` (criar a saída de áudio) nunca é respondido pela pilha de áudio do IOP emulado. A partir dele, os comandos RWA são respondidos no EE: 7/8 → `0x0B` (limpa a flag de transferência `0x5B1198`); a família par `0x2A`–`0x46` → cmd+1 com valor 0. `GR_AUDIO=1` mantém o caminho real |
| Carregador do módulo IOP do Bink | wrapper `0x39F1D0`, init `0x291700` | O Bink carrega o próprio IRX (`RAD_IOP_SIDE`, embutido no ELF em `0x5A4740`) com `sceSifLoadModuleBuffer`. O caminho LOADFILE do jogo não é atendido pelo IOP emulado, então o override entrega a cópia que está no EE. `GR_BINK=0` desliga os vídeos |
| `_sceSifSendCmd` → versão interna do runtime | `0x39CDC0` | Pacotes do `isceSifSendCmd` eram descartados |
| HLE da `libpad` | `0x3169E0`…`0x317698` | Liga as entradas da `libpad` do jogo ao HLE de controle do runtime (teclado + gamepad). `GR_PAD=0` desliga |
| Pular a tela de idiomas (inglês) | `0x37B738`, `0x1B7530` | `sceScfGetLanguage` devolve inglês e o "idioma já escolhido" devolve 1. `GR_LANGSELECT=1` mostra a tela |
| `PS2X_IOP_LOWPRIO_THROTTLE=126` | IOP | Com o áudio nulo, a thread de streaming do `RWA.IRX` (prioridade 0x7E) só gira num semáforo livre; ela passa a rodar a 1/16 |

Detalhes e o diário completo estão em `context/04-pal-sles54317-notes.md`.
