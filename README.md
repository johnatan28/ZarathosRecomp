<div align="center">

<img src="assets/banner.svg" alt="ZarathosRecomp — Ghost Rider (2007), PlayStation 2 to native PC" width="100%">

<br>

[![Origin](https://img.shields.io/badge/Origin-PlayStation%202-003791?style=for-the-badge&logo=playstation&logoColor=white)](#-the-mark-target-binary)
[![Target](https://img.shields.io/badge/Target-Windows%20x64-1c0604?style=for-the-badge&logo=windows&logoColor=white)](#%EF%B8%8F-how-to-play)
[![Method](https://img.shields.io/badge/Method-MIPS%20R5900%20%E2%86%92%20C%2B%2B%20static%20recomp-c8320f?style=for-the-badge)](#-the-contract-how-it-works)
[![Recompiler](https://img.shields.io/badge/Recompiler-PS2Recomp-ff9a2e?style=for-the-badge&logo=github&logoColor=white)](https://github.com/ran-j/PS2Recomp)
<br>
[![Release](https://img.shields.io/github/v/release/johnatan28/ZarathosRecomp?style=flat-square&label=Release&color=c8320f)](https://github.com/johnatan28/ZarathosRecomp/releases/latest)
[![Engine](https://img.shields.io/badge/Engine-RenderWare%203.7-4a0f05?style=flat-square)](#-the-mark-target-binary)
[![Serial](https://img.shields.io/badge/Serial-SLUS--21306-4a0f05?style=flat-square)](#-the-mark-target-binary)
[![License](https://img.shields.io/badge/License-GPL--3.0-ff9a2e?style=flat-square)](./LICENSE)
[![PRs](https://img.shields.io/badge/PRs-welcome-2e7d32?style=flat-square)](./CONTRIBUTING.md)

<br>

*The Spirit of Vengeance, riding without the console.*

**[⬇️ Download for Windows](https://github.com/johnatan28/ZarathosRecomp/releases/latest)**

<a href="https://recomplauncher.com/game/zarathosrecomp"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>

**[Screenshots](#-screenshots)** ·
**[What it adds](#-what-it-adds)** ·
**[How to play](#%EF%B8%8F-how-to-play)** ·
**[State of the game](#-state-of-the-game)** ·
**[Roadmap](#%EF%B8%8F-the-road-roadmap)** ·
**[Build](#%EF%B8%8F-forging-the-chain-build)** ·
**[Buy me a coffee](#-buy-me-a-coffee)**

</div>

---

## 🔥 What is this?

**ZarathosRecomp** is an unofficial, fan-made **native PC port** of **Ghost Rider** (Climax Studios / 2K Games, 2007) for the **PlayStation 2**. It is not an emulator with the game inside, and there is no BIOS to look for.

It is a **static recompilation**: the game's own MIPS R5900 (Emotion Engine) code is translated **ahead of time** into C++ by [PS2Recomp](https://github.com/ran-j/PS2Recomp), compiled for the PC and linked against a runtime that stands in for the PS2's hardware.

> [!CAUTION]
> **Neither this repository nor the download has any game code or data**: no ISO images, no PS2 BIOS, no original ELF, no extracted assets and no generated C++. The game is built **on your own PC, from your own disc**. Please don't ask for disc images.

---

## 📸 Screenshots

<img src="assets/screenshots/demon.jpg" alt="The Rider against a big demon in level 3" width="100%">

| | |
|:-:|:-:|
| <img src="assets/screenshots/bike.jpg" alt="Riding the Hell Cycle in level 2"> | <img src="assets/screenshots/fire.jpg" alt="Trail of fire in the biggest fight of level 3"> |
| <img src="assets/screenshots/chain.jpg" alt="Chain attack in level 3"> | <img src="assets/screenshots/level1.jpg" alt="Start of level 1"> |
| <img src="assets/screenshots/launcher.jpg" alt="The launcher's main menu"> | <img src="assets/screenshots/video.jpg" alt="Video settings in the launcher"> |

<sub>All from v0.1.0. The game is at 4x, with its original textures.</sub>

---

## ✨ What it adds

**Picture**
- **Resolution from 1x to 6x:** from the PS2's 640×448 up to 3840×2688.
- **16:9 or 4:3**, full screen or window (`F11`), on the monitor you choose.
- **HD texture packs** made for PCSX2 (`.dds` files): put them in the `texturas` folder. None is included. With part of a real pack, 98% of what level 1 draws was replaced.
- **The fire glows where it should.** In this game, just raising the resolution leaves a ghost of the flames beside them. Here it is corrected:

  <img src="assets/screenshots/glow.jpg" alt="The Rider's head at 1x, at 4x, and at 4x without the correction, which shows a displaced ghost of the flames" width="720">

**Sound**
- Music, voices and effects through the game's own sound driver, and movies with sound.
- **Improved sound**, optional and off by default: the game mixes its stereo music down to mono; this keeps both channels and more of the treble.

**Languages**
- The USA disc carries five languages, but the game always starts in English. Here you choose **English, French, Italian, German or Spanish**, for text, voices and movies.
- The launcher speaks **English, Portuguese, Spanish, French, German and Italian**.

**Comfort**
- **A launcher of its own** for picture, sound, keys, language and folders. It checks your copy and says what is wrong with it.
- **Keyboard or controller**, with every button remappable.
- **Faster loading:** level 3 takes about 6 seconds to load the first time and 3 the next, with an animation that keeps moving.
- **Your progress is one file**, a memory card image that is easy to back up.
- **On [RecompLauncher](https://recomplauncher.com/game/zarathosrecomp):** set up from your ISO and change the settings on the game's page. Play opens the launcher, or goes straight to the game if you prefer.

---

## 🏍️ How to play

| | |
|---|---|
| 🎯 **Game** | *Ghost Rider* for the **PlayStation 2**, **USA** release — NTSC-U, serial **SLUS-21306**. The European one (SLES-54317) does not work |
| 💿 **Your copy** | An **ISO** of your own disc. `.chd`, `.cso`, `.zso` and `.gz` have to be decompressed first |
| 🖥️ **PC** | 64-bit Windows 10/11, a processor with SSE4.1, a graphics card with OpenGL 3.3 |
| 💾 **Space** | 6 GB free to install; about 3.2 GB afterwards |

**With [RecompLauncher](https://recomplauncher.com/game/zarathosrecomp):** install it, run Easy Setup with your ISO and press Play.

**On your own:**

1. Download the zip from the **[latest release](https://github.com/johnatan28/ZarathosRecomp/releases/latest)** and extract the whole folder somewhere you can write to.
2. Open **`ZarathosLauncher.exe`** and choose **PLAY**, then **FIND THE GAME**, and pick your ISO.
3. The launcher copies the game's files and builds the game for your PC. That took between three and a half and five minutes on the test PC (Ryzen 7 3700X, 8 cores); a slower processor takes longer. It happens once, and nothing is downloaded.
4. **PLAY**.

If Windows or your antivirus complains, `ANTIVIRUS.txt` in the package explains why and what to check.

<details>
<summary><b>Default keys</b></summary>

| PS2 | Keyboard | PS2 | Keyboard |
|---|---|---|---|
| Left stick | `W` `A` `S` `D` | Right stick | `I` `J` `K` `L` |
| ✕ | `X` or `Space` | ○ | `C`, `Esc` or `Backspace` |
| □ | `Z` | △ | `V` |
| L1 / R1 | `Q` / `E` | L2 / R2 | Left / right `Shift` |
| L3 / R3 | Left / right `Ctrl` | Directional pad | Arrow keys |
| Start | `Enter` | Select | `Tab` |

</details>

---

## 🧭 State of the game

This is an **early test release**. What has been played so far:

| Level | State |
|---|---|
| **1** | ✅ Played by hand from start to end |
| **2** (on the bike) | ✅ Played by hand from start to end |
| **3** ("Meet the Devil") | 🟡 Played in part, with its biggest fight |
| **4 and beyond** | ⬜ Not tested yet. Tell us how far you get |

**Speed**, on the test PC (GeForce RTX 2070 SUPER, Ryzen 7 3700X, 32 GB), in the heaviest fight found so far:

| Resolution | First fight of level 3 | Heaviest fight of level 3 |
|---|---|---|
| **4x** (default) | 60 fps: 0 of 9 stretches below 58.5 | 60 fps: 0 of 4 |
| **6x** | 2 of 10 below 58.5; the slowest, 57.4 fps | 3 of 6 below 58.5; the slowest, 50.7 fps |

<sub>Stretches of 5 seconds, one run at each resolution, played by a robot with the v0.1.0 package in a 1080p window. At 6x the limit is the graphics card.</sub>

**Known problems**
- At 5x and 6x, the heaviest fights can fall below 60 fps, depending on the graphics card. Choose 4x or lower.
- The opening scene of level 3 comes without its black bars the first time the save is loaded after opening the game.
- While the window is minimized, the game slows to under 10 fps and its sound breaks up. Pause it first.
- The controller does not vibrate yet.
- Memory cards made by PCSX2 (8,650,752 bytes, with ECC) are refused for now.

Found something else? [Open an issue](https://github.com/johnatan28/ZarathosRecomp/issues) and attach the newest folder inside `logs`.

---

## ⛓️ The Road (roadmap)

| | Phase | Milestone | Status |
|:-:|---|---|:-:|
| 🔧 | **0** | Environment: Ghidra 12.2 + Emotion Engine extension, REA, PS2Recomp | ✅ Done |
| 🔍 | **1** | Target ELF (`SLUS_213.06`): sections, hashes, first Ghidra pass — RenderWare 3.7, Bink, PS2 SDK 3.0 | ✅ Done |
| 🗡️ | **2** | Function map: **334** SDK functions identified, **11,309** functions found (Ghidra + gap recovery) | ✅ Done |
| ⚒️ | **3** | Static recompilation — **11,211** recompiled, **98** stubs | ✅ Done |
| 🔥 | **4** | Runtime bring-up: the 9 original IOP `.IRX` drivers, menus, movies, levels, memory card | ✅ Done |
| ⚡ | **5** | Speed, sound and input. Levels 1 and 2 complete; the rest of the game still has to be played to the end | 🟡 In progress |
| 📦 | **6** | Release built on the player's PC, own launcher, RecompLauncher support | ✅ First release |
| 🌍 | **7** | The European release (SLES-54317): there is a start in the code, thanks to DedoMole | ⬜ Pending |

Detailed notes for every step live in [`context/`](./context/).

---

## 💀 The Damned (subsystems)

Every part of the PS2 has to be bound to the PC, one chain link at a time.

| | Part | How it runs here | Status |
|:-:|---|---|:-:|
| 🧠 | **Emotion Engine** (MIPS R5900 + MMI) | Translated to C++ ahead of time | ✅ |
| 🔺 | **VU1** (vector unit, transforms) | Compiled while playing by microVU, from PCSX2 | ✅ |
| 🖼️ | **GS / GIF / VIF / DMA** | Drawn by the graphics card (OpenGL 3.3), 1x to 6x | ✅ |
| 🧩 | **IOP** (I/O processor) | Runs the 9 original `.IRX` modules from your disc | ✅ |
| 🔊 | **SPU2 / RenderWare Audio** | 48 voices, envelopes and reverb | ✅ |
| 🎬 | **Bink movies** | Picture by the game's own code, sound decoded on the PC | ✅ |
| 💾 | **Memory card** | An 8 MB card image; loads and saves | ✅ |
| 🎮 | **DualShock 2** | Keyboard and controller, remappable. No vibration yet | 🟡 |

---

## 🔮 The Contract (how it works)

```mermaid
flowchart TB
    subgraph R[In the download: no game code]
        T[Translator<br/>PS2Recomp + function map]
        C[Compiler<br/>llvm-mingw]
        K[Runtime<br/>EE · VU · GS · IOP · SPU2]
    end
    subgraph P[On your PC]
        A[💿 Your ISO<br/>SLUS-21306] --> E[SLUS_213.06 and the game's files]
        E --> G[MIPS R5900 → C++]
        G --> O[Compiled code]
        O --> X[🔥 ZarathosRecomp.exe]
    end
    T --> G
    C --> O
    K --> X
```

**What lives where**

- **This repo** — game-specific configuration, symbol maps, the launcher, runtime overrides, our changes to PS2Recomp as patches, docs. Clean-room only.
- **[ran-j/PS2Recomp](https://github.com/ran-j/PS2Recomp)** — the title-agnostic recompiler and runtime.
- **Your PC** — your dump, the generated C++ and the built game. These never leave it.

---

## 📂 Repository layout

```text
ZarathosRecomp/
├── 📁 .github/             issue templates
├── 🖼️ assets/              project artwork and screenshots
├── 📜 context/             project context, roadmap, RE notes
├── 💿 game/                your ELF goes here (git-ignored)
├── 🚪 launcher/            ZarathosLauncher.exe
├── 🩹 patches/             our changes to PS2Recomp
├── 🔍 re/                  Ghidra scripts, symbol maps (.csv/.toml), recomp config
├── 🧩 runtime/             game-specific runtime hooks, overrides and HLE
├── 📦 setup/               builds everything, makes the release, and builds the game on the player's PC
├── 🧰 tools/               development tools
├── 🗂️ recomplauncher.json  how RecompLauncher installs and starts the game
├── 🤖 AGENTS.md            rules for AI coding agents & contributors
├── 🤝 CONTRIBUTING.md
└── ⚖️ LICENSE              GPL-3.0
```

---

## ⚒️ Forging the chain (build)

> For developers. To play, just [download the release](https://github.com/johnatan28/ZarathosRecomp/releases/latest).

You need 64-bit Windows, Git, CMake, Ninja and Python 3.11+ in `PATH`, and about 8 GB free.

1. Put `SLUS_213.06` from **your** disc in `game/`.
2. Run:

```powershell
python setup/build.py --version 0.1.0
```

It downloads the compiler, applies [`patches/ps2recomp`](./patches/ps2recomp/) to PS2Recomp, translates the game, builds everything and leaves the release zip in `dist/`. The rules for contributors and the shorter build cycles are in [`AGENTS.md`](./AGENTS.md).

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

Riders are welcome. Read [CONTRIBUTING.md](./CONTRIBUTING.md) first — the clean-room rules are not optional. Good first targets: playing past level 3 and reporting what you find, naming functions with evidence, the European release, reading CHD.

---

## 🙏 Credits

- **[DedoMole](https://github.com/DedoMole)** — the PAL port of this same game. Its runtime patch is the base ours is built on, and its notes and tools solved several problems here.
- **[PS2Recomp](https://github.com/ran-j/PS2Recomp)** by ran-j and contributors — the PlayStation 2 static recompiler and runtime this port is built on (GPL-3.0).
- **[PCSX2](https://github.com/PCSX2/pcsx2)** — microVU, the VU recompiler used here (GPL-3.0 or later), the texture pack format, and the reference for how the PS2 behaves.
- **[raylib](https://github.com/raysan5/raylib)**, **[FFmpeg](https://ffmpeg.org)**, **[xxHash](https://github.com/Cyan4973/xxHash)** and **[llvm-mingw](https://github.com/mstorsjo/llvm-mingw)** — window and input, movie decoding, texture names, and the compiler that comes in the release. The full list, with licenses, is in [`setup/licenses`](./setup/licenses/THIRD-PARTY.txt).
- **[Ghidra](https://github.com/NationalSecurityAgency/ghidra)** with **[ghidra-emotionengine-reloaded](https://github.com/chaoticgd/ghidra-emotionengine-reloaded)**, and **[REA](https://github.com/morluto/rea)** — the reverse engineering tools.
- **Climax Studios** — for making the game in the first place.

Sibling project: **[GabrielRecomp](https://github.com/johnatan28/GabrielRecomp)** — Van Helsing (2004, original Xbox) on native PC.

---

## ⚖️ Legal

ZarathosRecomp is an independent, non-commercial preservation and engineering project. It is **not affiliated with, endorsed by, or associated with** Marvel, 2K Games, Climax Studios, Sony Pictures or Sony Interactive Entertainment. *Ghost Rider* and all related names and marks belong to their respective owners. PlayStation is a trademark of Sony Interactive Entertainment Inc.

The code in this repository is licensed under the **GNU General Public License v3.0** — see [LICENSE](./LICENSE).

<div align="center">
<br>
<sub>🔥 Made by a fan, for the fans of the Spirit of Vengeance.</sub>
</div>
