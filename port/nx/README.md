# Vib-Ribbon on the Nintendo Switch

The port ([../README.md](../README.md)) as a Switch homebrew: the same
decompiled game and the same runtime, with the Switch in place of the web
page.

## Playing

You need your own copy of the game: none of its files are here.

1. Copy `vibribbon.nro` to `/switch/vibribbon/` on the SD card.
2. Put the disc image of *Vib-Ribbon* (PAL, SCES-02873) next to it: its
   `.cue` file and all of its `.bin` files.
3. For *Play with my own choice of CD* (*Грати з власним диском*): when the
   game asks for a music CD, a picker shows the SD card's folders over it.
   Choose a whole folder (Y), or tracks one by one (A, in the order wanted,
   from any folders), then put the disc in (Plus); B goes up a folder,
   Minus cancels. MP3, FLAC, OGG and WAV, up to 99 tracks. It starts where
   it was last (`music_dir.txt`), or in `/switch/vibribbon/music/`. When the
   game asks for the *Vib-Ribbon* disc again, that goes back in.
4. Start it from the Homebrew Menu, best through an installed title (full
   memory) rather than the Album.

The controller has the PlayStation's buttons: A Cross, B Circle, Y Square,
X Triangle, L/R L1/R1, ZL/ZR L2/R2, Plus Start, Minus Select; the left
stick works as the D-pad.

The picture is the lines drawn again at the screen's resolution, stretched
to 16:9. `/switch/vibribbon/settings.ini` can change that and more, one
`key=value` a line:

| Key          | 0                                    | 1                                      |
|--------------|--------------------------------------|----------------------------------------|
| `picture`    | sharp lines (the default)            | the console's 512 × 288, enlarged      |
| `screen`     | 4:3, as on a television of the time  | 16:9 (the default)                     |
| `hq_music`   | as the console played it (mono, 22 kHz) | the disc's stereo 44.1 kHz (the default) |
| `gaussian`   | sounds interpolated linearly (the default) | the sound chip's Gaussian filter |
| `cross_on_a` | B is Cross, A Circle (the PlayStation's places) | A is Cross, B Circle (the default) |

The game never saved anything; its high scores and options are kept in
`/switch/vibribbon/record.bin`, the log in `vib.log`.

## Українська

The port is in Ukrainian in place of English: on the game's language screen,
УКРАЇНСЬКА stands where ENGLISH was. Every word the game draws is
translated: the menus, the messages, the results and Vibri's comments, the
"How to play" tutorial (which names the Switch's buttons: A for Cross).

None of the game's data is in the NRO. The game draws its words as lines,
in models of the English version; `tools/translate.py` takes the words'
lines out of them and draws Ukrainian ones in the game's manner
(`tools/uafont.py`: tall, narrow letters of straight strokes, and the round
letters of its titles), and writes what to take out and what to add as a
patch, `romfs/ua.bin`. On the Switch, `host/ua.cpp` applies it to the files
of the player's disc as they are read (the archives, and the one linked into
each executable), and sends the game to them. The texts drawn with the line
font (results, comments) are Ukrainian in `src/game/TitleDraw.cpp`
(`PORT_NX`, CP1251), with the font's Cyrillic letters added by the patch
(`src/game/Font.cpp`).

To change the translation, edit the table in `tools/translate.py` and make
the patch again from a disc image (Python 3, Pillow, Shapely):

```sh
python3 port/nx/tools/translate.py disc.bin port/nx/romfs/ua.bin previews/
```

`previews/` gets a picture of each model changed.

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
  files and makes audio CDs of the music; `picker.cpp` chooses the music
  on the SD card; `fiber.s` switches the native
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
build/nx/headless/headless disc.cue 4500 shots ua=port/nx/romfs/ua.bin 400:8 405:0 600:4000 605:0
```

runs 4500 frames, writes a picture (PPM) every 50 frames into `shots/`, and
presses buttons on given frames (`frame:buttons`, the PlayStation's bits in
hex: 8 Start, 4000 Cross, 0 none).
