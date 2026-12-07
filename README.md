<div align="center">

<img src="assets/banner.svg" alt="ZarathosRecomp — Ghost Rider (2007), PlayStation 2 to native PC" width="100%">

<br>

[![Origin](https://img.shields.io/badge/Origin-PlayStation%202-003791?style=for-the-badge&logo=playstation&logoColor=white)](#-the-mark-target-binary)
[![Target](https://img.shields.io/badge/Target-Windows%20x64-1c0604?style=for-the-badge&logo=windows&logoColor=white)](#%EF%B8%8F-forging-the-chain-build)
[![Method](https://img.shields.io/badge/Method-MIPS%20R5900%20%E2%86%92%20C%2B%2B%20static%20recomp-c8320f?style=for-the-badge)](#-the-contract-how-it-works)
[![Recompiler](https://img.shields.io/badge/Recompiler-PS2Recomp-ff9a2e?style=for-the-badge&logo=github&logoColor=white)](https://github.com/ran-j/PS2Recomp)
<br>
[![Status](https://img.shields.io/badge/Status-Bring--up%20%C2%B7%20first%20level%20renders-c8320f?style=flat-square)](#%EF%B8%8F-the-road-roadmap)
[![Engine](https://img.shields.io/badge/Engine-RenderWare%203.7-4a0f05?style=flat-square)](#-the-mark-target-binary)
[![Serial](https://img.shields.io/badge/Serial-SLUS--21306-4a0f05?style=flat-square)](#-the-mark-target-binary)
[![License](https://img.shields.io/badge/License-GPL--3.0-ff9a2e?style=flat-square)](./LICENSE)
[![PRs](https://img.shields.io/badge/PRs-welcome-2e7d32?style=flat-square)](./CONTRIBUTING.md)

<br>

*The Spirit of Vengeance, riding without the console.*

**[How to play](#%EF%B8%8F-how-to-play)** ·
**[Roadmap](#%EF%B8%8F-the-road-roadmap)** ·
**[Subsystems](#-the-damned-subsystems)** ·
**[How it works](#-the-contract-how-it-works)** ·
**[Build](#%EF%B8%8F-forging-the-chain-build)** ·
**[Buy me a coffee](#-buy-me-a-coffee)**

</div>

---

## 🔥 What is this?

**ZarathosRecomp** is an unofficial, fan-made **native PC port** of **Ghost Rider** (Climax Studios / 2K Games, 2007) for the **PlayStation 2**.

It is a **static recompilation**: the game's own MIPS R5900 (Emotion Engine) code is translated **ahead of time** into C++ by [PS2Recomp](https://github.com/ran-j/PS2Recomp), compiled with a modern compiler and linked against a runtime that stands in for the PS2's hardware — EE, VU, GS, IOP and the SDK. Reverse engineering is done in **Ghidra** with the Emotion Engine extension and **REA**.

> [!CAUTION]
> **This repository contains no game code or data**: no ISO images, no PS2 BIOS, no original ELF, no extracted assets and no generated C++. Everything game-derived is produced **on your own PC, from your own copy**. Please don't ask for disc images.

---

## 🏍️ How to play

> [!IMPORTANT]
> **Not playable yet.** The game boots, plays its Bink movies, reaches the title screen and menus, and the first level renders (Ghost Rider, HUD and 3D scenery) — but gameplay runs at only **~2–3 fps** for now, because the VU1 vector unit is still interpreted. There are no releases yet: watch or star the repo to know when the first one lands.

When it is playable, you will need:

| | |
|---|---|
| 🎯 **Game** | *Ghost Rider* for the **PlayStation 2** — NTSC-U, serial **SLUS-21306** (v1.01) |
| 💿 **Your copy** | A dump of **your own disc** |
| 🖥️ **PC** | 64-bit Windows 10/11 |
| 🚀 **Easiest way** | [RecompLauncher](https://recomplauncher.com) support is planned, like its sibling [GabrielRecomp](https://github.com/johnatan28/GabrielRecomp) |

---

## ⛓️ The Road (roadmap)

| | Phase | Milestone | Status |
|:-:|---|---|:-:|
| 🔧 | **0** | Environment: Ghidra 12.2 + Emotion Engine extension, REA, PS2Recomp | ✅ Done |
| 🔍 | **1** | Target ELF (`SLUS_213.06`): sections, hashes, first Ghidra pass — RenderWare 3.7, Bink, PS2 SDK 3.0 | ✅ Done |
| 🗡️ | **2** | Function map: **334** SDK functions identified, **11,309** functions found (Ghidra + gap recovery) | ✅ Done |
| ⚒️ | **3** | Static recompilation — **11,211** recompiled, **98** stubs; native `ZarathosRecomp.exe` builds | ✅ Done |
| 🔥 | **4** | Runtime / HLE bring-up — the 9 original IOP `.IRX` drivers, RenderWare Audio HLE, MMI fixes, **title screen, menus and first level on screen**, memory card reads, Bink movies with correct colours | 🟡 In progress |
| ⚡ | **5** | Speed (VU1), audio (SPU2), input and full gameplay verification | ⬜ Pending |
| 📦 | **6** | Release: build-on-player-PC setup, RecompLauncher listing | ⬜ Pending |

Detailed notes for every step live in [`context/`](./context/).

---

## 💀 The Damned (subsystems)

Every part of the PS2 has to be bound to the PC, one chain link at a time.

| | Part | What has to happen | Status |
|:-:|---|---|:-:|
| 🧠 | **Emotion Engine** (MIPS R5900 + MMI) | Lifted to C++ ahead of time; 128-bit MMI ops (HI/LO, PEXEW & co.) fixed | ✅ runs the game |
| 🔺 | **VU1** (vector unit, transforms) | Microprograms are interpreted (~95% of the EE thread in gameplay); compiling them is the big speed win | 🟡 correct, slow |
| 🖼️ | **GS / GIF / VIF / DMA** | Display lists drawn by the runtime's rasteriser, 640×448 double-buffered | 🟡 menus + first level |
| 🧩 | **IOP** (I/O processor) | The 9 original `.IRX` modules load and run (pad, memory card, audio, file system) | ✅ |
| 🔊 | **SPU2 / RenderWare Audio** | RWA handshake and DMA in HLE; sound output still missing | ⬜ |
| 🎬 | **Bink movies** | Play with correct colours | 🟡 no movie audio |
| 💾 | **Memory card** | Device-level HLE (MC2 over DBC sockets) | 🟡 reads; saving untested |
| 🎮 | **DualShock 2** | Pad through the runtime; scripted input for tests | 🟡 |

---

## 🔮 The Contract (how it works)

```mermaid
flowchart TB
    A[💿 Your Ghost Rider disc<br/>SLUS-21306] -->|extract| B[SLUS_213.06 ELF<br/>+ IRX modules]
    B --> C[Ghidra 12.2 + Emotion Engine<br/>+ REA]
    C -->|function map| D[PS2Recomp<br/>ps2xAnalyzer + ps2xRecomp]
    D --> E[MIPS R5900 → C++]
    E --> F[MSVC / C++20]
    G[ps2xRuntime<br/>EE · VU · GS · IOP · SDK] --> F
    H[ZarathosRecomp overrides<br/>HLE & game fixes] --> F
    F --> I[🔥 ZarathosRecomp.exe]
```

**What lives where**

- **This repo** — game-specific configuration, symbol maps, Ghidra scripts, runtime overrides and HLE, docs. Clean-room only.
- **[ran-j/PS2Recomp](https://github.com/ran-j/PS2Recomp)** — the title-agnostic recompiler and runtime.
- **Your PC** — your dump, the generated C++ and the built game. These never leave it.

---

## 📂 Repository layout

```text
ZarathosRecomp/
├── 📁 .github/           issue templates
├── 🖼️ assets/            project artwork (original, no game assets)
├── 📜 context/           project context, roadmap, setup guide, RE notes
├── 💿 game/              your ELF and modules go here (git-ignored)
├── 🔍 re/                Ghidra scripts, symbol maps (.csv/.toml), recomp config
├── 🧩 runtime/           game-specific runtime hooks, overrides and HLE
├── 🧰 tools/             PS2Recomp checkout (git-ignored)
├── 🤖 AGENTS.md          rules for AI coding agents & contributors
├── 🤝 CONTRIBUTING.md
└── ⚖️ LICENSE            GPL-3.0
```

---

## ⚒️ Forging the chain (build)

> For developers. Players: wait for a release.

<details>
<summary><b>Prerequisites</b></summary>

- Windows 10/11 x64
- Visual Studio 2022 Build Tools (MSVC, C++20) and CMake
- Ghidra 12.2 + [ghidra-emotionengine-reloaded](https://github.com/chaoticgd/ghidra-emotionengine-reloaded), JDK 25 (64-bit)
- [REA](https://github.com/morluto/rea) (`rea-agents`)
- [PS2Recomp](https://github.com/ran-j/PS2Recomp) built in `tools/PS2Recomp`
- Your own dump of *Ghost Rider* (PS2, SLUS-21306)

</details>

<details>
<summary><b>Steps</b></summary>

1. Set up the tools with [`context/02-environment-setup.md`](./context/02-environment-setup.md).
2. Put the main ELF (`SLUS_213.06`) from **your** disc into `game/`.
3. Follow the milestones in [`context/01-roadmap.md`](./context/01-roadmap.md).

</details>

---

## 🎯 The mark (target binary)

<details>
<summary><b>Known facts about the target binary</b></summary>

| Field | Value |
|---|---|
| Title | Ghost Rider (2007) |
| Serial / ELF | **SLUS-21306** (NTSC-U, v1.01) / `SLUS_213.06` |
| CPU | MIPS R5900 (Emotion Engine) with MMI and VU0 macro mode |
| Entry / `_gp` | `0x0025B718` / `0x005B7E70` |
| Engine | RenderWare Graphics/Physics/Audio/FS **3.7**, Bink Video, PS2 SDK 3.0.0 |
| Functions | **11,309** (11,211 recompiled, 98 stubs) |
| IOP modules | SIO2MAN, DBCMAN, SIO2D, PADMAN, LIBSD, SDRDRV, RTFSSIOP, RWA, MC2_D |

</details>

---

## ☕ Buy me a coffee

ZarathosRecomp is free and always will be: nothing is locked behind a donation, and no game is sold here. If you want to help keep the Rider on the road, you can send a tip from anywhere in the world with PayPal.

<p align="center">
  <img src="assets/donate-paypal-qr.png" alt="PayPal QR code: Johnatan Sales" width="220"><br>
  <sub>Scan with your phone's camera or the PayPal app.</sub>
</p>

Starring the repo, testing and sending bug reports help just as much. Thank you!

---

## 🤝 Contributing

Riders are welcome. Read [CONTRIBUTING.md](./CONTRIBUTING.md) first — the clean-room rules are not optional. Good first targets: naming functions with evidence, HLE for an SDK call, VU1 and GS accuracy, audio.

---

## 🙏 Credits

- **[PS2Recomp](https://github.com/ran-j/PS2Recomp)** by ran-j and contributors — the PlayStation 2 static recompiler and runtime this port is built on (GPL-3.0).
- **[ghidra-emotionengine-reloaded](https://github.com/chaoticgd/ghidra-emotionengine-reloaded)** — Ghidra processor and loader for the Emotion Engine (MIPS R5900 / MMI / VU0).
- **[Ghidra](https://github.com/NationalSecurityAgency/ghidra)** — the reverse engineering suite.
- **[REA (Reverse Engineer Anything)](https://github.com/morluto/rea)** — evidence-driven MCP bridge for AI-assisted reverse engineering.
- **[PCSX2](https://github.com/PCSX2/pcsx2)** — reference for how the PS2 hardware behaves.
- **Climax Studios** — for making the game in the first place.

Sibling project: **[GabrielRecomp](https://github.com/johnatan28/GabrielRecomp)** — Van Helsing (2004, original Xbox) on native PC, first test release out.

---

## ⚖️ Legal

ZarathosRecomp is an independent, non-commercial preservation and engineering project. It is **not affiliated with, endorsed by, or associated with** Marvel, 2K Games, Climax Studios, Sony Pictures or Sony Interactive Entertainment. *Ghost Rider* and all related names and marks belong to their respective owners. PlayStation is a trademark of Sony Interactive Entertainment.

The code in this repository is licensed under the **GNU General Public License v3.0** — see [LICENSE](./LICENSE).

<div align="center">
<br>
<sub>🔥 Made by a fan, for the fans of the Spirit of Vengeance.</sub>
</div>
