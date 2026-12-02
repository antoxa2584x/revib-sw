# Vib-Ribbon on the Nintendo Switch

The port ([../README.md](../README.md)) as a Switch homebrew: the same
decompiled game and the same runtime, with the Switch in place of the web
page.

## Playing

You need your own copy of the game: none of its files are here.

1. Copy `vibribbon.nro` to `/switch/vibribbon/` on the SD card.
2. Put the disc image of *Vib-Ribbon* (PAL, SCES-02873) next to it: its
   `.cue` file and all of its `.bin` files.
3. For *Play with my own CD*, put folders of music (MP3, FLAC, OGG, WAV) in
   `/switch/vibribbon/music/`. Each folder is an audio CD, its files the
   tracks in the order of their names (up to 99); files directly in
   `music/` make one CD too.
4. Start it from the Homebrew Menu, best through an installed title (full
   memory) rather than the Album.

**Minus + Plus** opens the host's menu (the game pauses):

- **Disc in the drive**: open the lid and put in the game's disc, a folder
  of music, or nothing. The game asks for the music CD itself after *Play
  with my own CD*; choose a folder here when it does.
- **Picture**: the lines drawn again at the screen's resolution, or the
  console's 512 × 288, enlarged.
- **Screen**: 4:3 as on a television of the time, or stretched to 16:9.
- **Music**: the disc's stereo 44.1 kHz, or as the console played it (mono,
  22 kHz).
- **Sounds**: interpolated linearly, or with the sound chip's Gaussian filter.
- **Buttons**: A is Cross (and B Circle), or the PlayStation's places (B is
  Cross).

The controller has the PlayStation's buttons: Y Square, X Triangle, L/R
L1/R1, ZL/ZR L2/R2, Plus Start, Minus Select; the left stick works as the
D-pad.

The game never saved anything; its high scores and options are kept in
`/switch/vibribbon/record.bin`, the settings in `settings.ini`, the log in
`vib.log`.

## How it works

- Each executable (title, game, kiosk) is built with Emscripten as
  standalone WebAssembly (`-DPORT_NX`: no JavaScript, no Asyncify), and
  wasm2c turns it into C. The game's 1999 C++ keeps its 32-bit pointers (the
  ordering tables' 24-bit links, the models relocated in place) without a
  change, and each executable starts afresh in its own memory, as the
  loader started them.
- `host/` is the page: `main.cpp` runs the executables in turn with the
  LoaderData they hand on, and answers the runtime's calls (`psx.h`'s
  `js_*`); `video.cpp` draws the frames with SDL2 (the sharp lines as
  triangles, their edges smoothed); `disc.cpp` reads the `.cue` and `.bin`
  files and makes audio CDs of the music; `fiber.s` switches the native
  stacks of the game's sound thread, a fiber.
- The host sleeps and reads the discs at once, so the runtime needs no
  Asyncify: `sys.cpp`'s fibers call the host instead (`nx_fiber_*`).

## Building

Linux or WSL 2, with [Emscripten](https://emscripten.org) 6.0.13,
[wabt](https://github.com/WebAssembly/wabt) 1.0.42 (for wasm2c) and devkitPro
(`switch-dev`, `switch-sdl2`):

```sh
source ~/emsdk/emsdk_env.sh
make -f port/nx/Makefile WABT=~/wabt-1.0.42 -j8
```

The NRO is `build/nx/out/vibribbon.nro`. `port/nx/icon.jpg` (256 × 256), if
there is one, becomes its icon.

`host/third_party` holds the single-file libraries it uses: dr_wav, dr_flac,
dr_mp3 (public domain or MIT-0), stb_vorbis and stb_truetype (public domain
or MIT).

## Testing without the console

`make -f port/nx/Makefile WABT=~/wabt-1.0.42 headless` builds
`build/nx/headless/headless`, the same executables on Linux with no screen,
as fast as they go:

```sh
build/nx/headless/headless disc.cue 4500 shots 400:8 405:0 600:4000 605:0
```

runs 4500 frames, writes a picture (PPM) every 50 frames into `shots/`, and
presses buttons on given frames (`frame:buttons`, the PlayStation's bits in
hex: 8 Start, 4000 Cross, 0 none).
