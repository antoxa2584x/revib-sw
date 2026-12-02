/*
 * The Switch's host: what the page (port/web) is to the port in the browser.
 * It runs the executables (WebAssembly turned into C by wasm2c), and gives
 * them the screen, the sound, the controller, and the discs from the SD card.
 */
#ifndef NX_HOST_H
#define NX_HOST_H

#include <stdint.h>
#include <stdio.h>
#include <string>
#include <vector>

/* everything lives here on the SD card */
#define VIB_DIR "sdmc:/switch/vibribbon"

/* --- discs (disc.cpp) --- */

#define SECTOR 2352
#define SECTOR_SAMPLES 588

/* an audio track of a music CD: decoded (interleaved 16-bit stereo, 44100 Hz) when first played */
struct PcmTrack {
    std::string path;
    std::string name;
    uint32_t frames = 0;  /* at 44100 Hz */
    uint32_t sectors = 0;
    std::vector<int16_t> samples;
    bool silence = false;

    bool load();          /* decodes it, if it is not yet */
};

struct Track {
    int number = 0;
    bool audio = false;
    bool gap = false;     /* the silence between two tracks of a music CD */
    int firstSector = 0;  /* index 0 */
    int start = 0;        /* index 1 */
    /* sectors from a .bin file */
    int file = -1;
    long offset = 0;      /* of `firstSector` in the file */
    int sectorSize = SECTOR;
    int dataOffset = 0;
    /* or decoded music */
    PcmTrack* pcm = nullptr;
};

struct Disc {
    std::string label;
    std::vector<Track> tracks;
    int leadOut = 0;
    std::vector<FILE*> files;
    std::vector<PcmTrack*> pcm;
    bool music = false;

    ~Disc();
    /* the starts of the tracks, then the lead-out (sectors from 00:02:00) */
    std::vector<int> toc() const;
    /* a whole sector: 1, or 0 beyond the disc */
    int raw(int lba, uint8_t* dest);
    /* the 2048 bytes of data of a sector of the data track */
    bool data(int lba, uint8_t* dest);
};

/* the game's disc from a .cue sheet and its .bin files, or null (`error` says why) */
Disc* DiscFromCue(const std::string& path, std::string& error);
/* the first .cue in `dir` */
std::string FindCue(const std::string& dir);

/* a folder of music: its name, and the audio CD made of it once chosen */
struct Album {
    std::string name;
    std::string dir;   /* the files' folder (empty: the files are paths) */
    std::vector<std::string> files;
};
/* the folders in VIB_DIR/music (its own files are one album too) */
std::vector<Album> ScanMusic();
/* the same, of another folder */
std::vector<Album> ScanMusicIn(const std::string& root);
/* an audio CD of the album's tracks, each after two seconds of silence; `progress` is told as they are measured */
Disc* AudioDisc(const Album& album, void (*progress)(int done, int of));

/* --- the Ukrainian translation (ua.cpp) --- */

/* reads the patch made by port/nx/tools/translate.py and rebuilds, from the game's disc, the files it changes */
bool UaInit(Disc* disc, const std::string& patchPath);
/* a sector of a file rebuilt (past the end of the disc): 1, or 0 if it is not one */
bool UaRead(int lba, uint8_t* dest);
/* a sector of the disc as read: the directories send the game to the files rebuilt */
void UaPatchSector(int lba, uint8_t* sector);

/* --- the music picker (picker.cpp): files of the SD card chosen for an audio CD --- */

enum { PICKER_NONE, PICKER_CANCEL, PICKER_INSERT };
/* shown over the game, from folder `dir` */
void PickerOpen(const std::string& dir);
bool PickerIsOpen();
/* the controller this frame; PICKER_INSERT with the paths of the tracks chosen, in order */
int PickerInput(uint64_t held, uint64_t down, std::vector<std::string>& files);
void PickerDraw();
/* the folder it was last in */
std::string PickerDir();

/* --- the screen (video.cpp) --- */

enum { PICTURE_SHARP, PICTURE_CONSOLE };
enum { SCREEN_4_3, SCREEN_16_9 };

bool VideoInit();
void VideoQuit();
/* a frame of the game, kept to draw (again, under a message) */
void VideoSetFrame(const uint8_t* rgba, int w, int h, const int32_t* ops, int n, int fallback);
/* draws the frame kept, as the settings say; messages go on top before VideoPresent() */
void VideoDrawFrame(int picture, int screen);
void VideoPresent();

/* the messages' drawing, in 1280 x 720 */
void VideoRect(int x, int y, int w, int h, uint32_t rgb, int alpha);
/* text (UTF-8) at (x, y) (its top), `size` pixels high; its width */
int VideoText(int x, int y, const char* text, uint32_t rgb, int size = 32);
int VideoTextWidth(const char* text, int size = 32);

/* --- the host's log --- */

void Log(const char* format, ...);

#endif
