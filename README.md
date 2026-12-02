<p align="center"><img src="docs/banner.gif" alt="Vib-Ribbon on the Nintendo Switch" width="100%"></p>

<h1 align="center">Vib-Ribbon for Nintendo Switch</h1>

<p align="center">
  A native Nintendo Switch homebrew port of <b>Vib-Ribbon</b> (PlayStation, 1999),<br>
  built from the <a href="https://github.com/PawiX25/revib">revib</a> C++ decompilation.
</p>

<p align="center">
  <a href="https://github.com/antoxa2584x/revib-sw/releases/latest"><img alt="Latest release" src="https://img.shields.io/github/v/release/antoxa2584x/revib-sw?style=flat-square"></a>
  <img alt="Platform" src="https://img.shields.io/badge/platform-Nintendo%20Switch-e60012?style=flat-square">
  <img alt="Game" src="https://img.shields.io/badge/game-SCES--02873%20(PAL)-555?style=flat-square">
</p>

---

> [!IMPORTANT]
> **No game files are included.** This repository and its releases contain
> only code. You need your own disc image of *Vib-Ribbon*.

## Features

- **Native port**: the game's own decompiled code, not an emulator.
- **Sharp lines**: the vector graphics are redrawn at the Switch's
  resolution, in 16:9 or 4:3.
- **Your own music**: *Play with music from the SD card* — pick MP3, FLAC,
  OGG or WAV files from the SD card whenever the game asks for a music CD.
- **High-quality audio**: the disc's stereo 44.1 kHz music by default.
- **Saves**: high scores and options are kept (the original never saved).
- **Ukrainian**: a full translation as a sixth language (УКРАЇНСЬКА),
  menus, tutorial and Vibri's comments included.
- **Switch controls**: A confirms, B goes back; the left stick works as the
  D-pad.

## Requirements

| What                | Details                                                     |
|---------------------|-------------------------------------------------------------|
| Console             | Nintendo Switch with custom firmware (Atmosphère) and the Homebrew Menu |
| Game                | **Vib-Ribbon, PAL (Europe), SCES-02873** — your own dump    |
| Disc image format   | `.cue` + `.bin` (all tracks: the data track and the audio tracks) |

> [!NOTE]
> Only the **European PAL release, SCES-02873**, is supported: the port is
> built from that version's code and reads its files. The Japanese release
> (SCPS-10074 / SCPS-45469) will not work. A Redump-style dump
> (`Vib-Ribbon (Europe) (En,Fr,De,Es,It).cue` with its `(Track N).bin`
> files) is what it expects; any file names work as long as the `.cue`
> lists them.

## Installing on the Switch

1. **Download** from the [latest release](https://github.com/antoxa2584x/revib-sw/releases/latest):
   - `vibribbon.nro` — the game (required);
   - `Vib-Ribbon-forwarder-01dfad0fed7a0000.nsp` — an optional HOME-menu forwarder.
2. **Copy the game** to the SD card:
   ```
   SD:/switch/vibribbon/vibribbon.nro
   ```
3. **Copy your disc image** into the same folder: the `.cue` file and
   **all** of its `.bin` files.
   ```
   SD:/switch/vibribbon/
   ├── vibribbon.nro
   ├── Vib-Ribbon (Europe) (En,Fr,De,Es,It).cue
   ├── Vib-Ribbon (Europe) (En,Fr,De,Es,It) (Track 01).bin
   ├── Vib-Ribbon (Europe) (En,Fr,De,Es,It) (Track 02).bin
   └── ...
   ```
4. *(Optional)* **Install the forwarder** `.nsp` with your usual installer
   (DBI, Tinfoil, Goldleaf, ...). It puts a *Vib-Ribbon* icon on the HOME
   menu that starts `/switch/vibribbon/vibribbon.nro`, with full memory.
5. *(Optional)* Put music for *Play with music from the SD card* in
   `SD:/switch/vibribbon/music/` (or any folder: the picker can browse the
   whole card).
6. **Start it** from the forwarder's icon, or from the Homebrew Menu opened
   through a game (hold **R** while starting a game) — not from the Album,
   which has too little memory.

## Controls

| Switch      | PlayStation |
|-------------|-------------|
| A           | Cross (confirm) |
| B           | Triangle (back) |
| X           | Circle      |
| Y           | Square      |
| L / R       | L1 / R1     |
| ZL / ZR     | L2 / R2     |
| Plus        | Start       |
| Minus       | Select      |
| D-pad / left stick | D-pad |

**Music picker** (when the game asks for a music CD): **Y** takes a whole
folder, **A** adds tracks one by one (in order, from any folders), **Plus**
puts the disc in, **B** goes up a folder, **Minus** cancels. Up to 99
tracks.

## Settings

Create `SD:/switch/vibribbon/settings.ini`, one `key=value` per line:

| Key          | `0`                                    | `1`                                     |
|--------------|----------------------------------------|-----------------------------------------|
| `picture`    | sharp lines *(default)*                | the console's 512 × 288, enlarged       |
| `screen`     | 4:3                                    | 16:9 *(default)*                        |
| `hq_music`   | as the console played it (mono, 22 kHz) | the disc's stereo 44.1 kHz *(default)* |
| `gaussian`   | linear sound interpolation *(default)* | the sound chip's Gaussian filter        |
| `cross_on_a` | PlayStation layout (B Cross, A Circle) | A Cross, B Triangle *(default)*         |

Files the game writes in `SD:/switch/vibribbon/`: `record.bin` (scores and
options), `music_dir.txt` (the picker's last folder), `vib.log` (the log).

## Troubleshooting

| Problem | Fix |
|---------|-----|
| *No disc image found* | The `.cue` must be in `/switch/vibribbon/`, next to the `.nro`. |
| *The disc image needs "…" next to its .cue* | A `.bin` the `.cue` lists is missing or renamed. |
| Crashes or does not start from the Album | Start it from the forwarder or from a game (hold R). |
| Something else | Look at `/switch/vibribbon/vib.log` and open an issue with it. |

## Building from source

Linux or WSL 2, with [Emscripten](https://emscripten.org) 6.0.13,
[wabt](https://github.com/WebAssembly/wabt) 1.0.42 and devkitPro
(`switch-dev`, `switch-sdl2`):

```sh
git clone --recursive https://github.com/antoxa2584x/revib-sw.git
cd revib-sw
source ~/emsdk/emsdk_env.sh
make -f port/nx/Makefile WABT=~/wabt-1.0.42 -j8
```

The result is `build/nx/out/vibribbon.nro`. An optional `port/nx/icon.jpg`
(256 × 256) becomes its icon; it is not in the repository.

How the port works (the executables turned into C with wasm2c, the libnx/SDL2
host, the Ukrainian patch, a headless Linux runner for testing) is described
in [port/nx/README.md](port/nx/README.md). The decompilation itself, and
how to rebuild the original, byte-identical PlayStation executables, is in
the upstream [revib](https://github.com/PawiX25/revib) repository.

## Repository layout

| Path         | What                                                    |
|--------------|---------------------------------------------------------|
| `port/nx/`   | the Switch port: host, build, translation tools, tests  |
| `port/`      | the runtime standing in for the PlayStation (shared with the web port) |
| `src/game/`  | the game's decompiled C++ source                        |
| `include/`   | PSY-Q headers, the SGI STL, the build's own headers     |
| `tools/`     | decompilation and modding tools                         |

## Credits

- **[revib](https://github.com/PawiX25/revib)** by PawiX25 — the C++
  decompilation and the web port's runtime this port is built on.
- The open-ribbon project, and the tools splat, maspsx, asm-differ,
  decomp-permuter, m2c and decompals/old-gcc.
- dr_wav, dr_flac, dr_mp3, stb_vorbis and stb_truetype for the host.
- Switch port and Ukrainian translation: Anton Artemov.

## Legal

*Vib-Ribbon* © Sony Interactive Entertainment / NanaOn-Sha. This is an
unofficial fan project, not affiliated with or endorsed by Sony, NanaOn-Sha
or Nintendo. It contains no game data: you must own the game and dump it
yourself. Do not open issues asking for game files.
