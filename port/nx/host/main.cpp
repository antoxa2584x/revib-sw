/*
 * The Switch's host: the machine of port/web/vib.js. It runs the title, the
 * game and the kiosk in turn (each a WebAssembly module made C by wasm2c,
 * instantiated afresh as the loader loaded each executable), with the
 * LoaderData they hand on; it answers their calls to the page (psx.h's js_*)
 * with the screen, the sound, the controller and the discs; and it has a menu
 * of its own (Minus and Plus together) for the drive and the settings.
 */
#include <setjmp.h>
#include <stdarg.h>
#include <string.h>
#include <malloc.h>
#include <sys/stat.h>
#include <algorithm>
#include <switch.h>
#include <SDL2/SDL.h>

#include "host.h"

extern "C" {
#include "title.h"
#include "game.h"
#include "kiosk.h"
#include "wasm-rt-exceptions.h"
#include "wasm-rt-impl.h"
}

struct w2c_env {
    int unused;
};
struct w2c_wasi__snapshot__preview1 {
    int unused;
};
static w2c_env s_env;
static w2c_wasi__snapshot__preview1 s_wasi;

/* --- the log --- */

static FILE* s_log;

void Log(const char* format, ...)
{
    if (s_log == nullptr) {
        return;
    }
    va_list args;
    va_start(args, format);
    vfprintf(s_log, format, args);
    va_end(args);
    fflush(s_log);
}

/* --- the modules --- */

struct ModuleOps {
    const char* name;
    size_t size;
    void (*instantiate)(void*);
    void (*free)(void*);
    wasm_rt_memory_t* (*memory)(void*);
    void (*initialize)(void*);
    u32 (*bootMain)(void*);
    void (*fiberRun)(void*, u32);
    u32 (*loaderData)(void*);
    u32 (*loaderDataSize)(void*);
    void (*loaderRestored)(void*);
    void (*setHqMusic)(void*, u32);
    void (*setGaussian)(void*, u32);
};

#define MODULE(m)                                                                   \
    {                                                                               \
        #m, sizeof(w2c_##m),                                                        \
        [](void* i) { wasm2c_##m##_instantiate((w2c_##m*)i, &s_env, &s_wasi); },   \
        [](void* i) { wasm2c_##m##_free((w2c_##m*)i); },                            \
        [](void* i) { return w2c_##m##_memory((w2c_##m*)i); },                      \
        [](void* i) { w2c_##m##_0x5Finitialize((w2c_##m*)i); },                     \
        [](void* i) { return w2c_##m##_port_boot_main((w2c_##m*)i); },              \
        [](void* i, u32 id) { w2c_##m##_port_fiber_run((w2c_##m*)i, id); },         \
        [](void* i) { return w2c_##m##_port_loader_data((w2c_##m*)i); },            \
        [](void* i) { return w2c_##m##_port_loader_data_size((w2c_##m*)i); },       \
        [](void* i) { w2c_##m##_port_loader_restored((w2c_##m*)i); },               \
        [](void* i, u32 on) { w2c_##m##_port_set_hq_music((w2c_##m*)i, on); },      \
        [](void* i, u32 on) { w2c_##m##_port_set_gaussian((w2c_##m*)i, on); },      \
    }

/* LoaderData's `next`: 0 the title, 1 the game, 2 the kiosk */
static const ModuleOps s_modules[3] = { MODULE(title), MODULE(game), MODULE(kiosk) };

static const ModuleOps* s_module;
static void* s_instance;
static uint8_t* s_mem;
static u32 s_loaderAddr;
static std::vector<uint8_t> s_loaderData;
static bool s_mainDone;
static jmp_buf s_exitJump;

/* LoaderData's params.game (GameParams.h's GameRecord): the high scores and the options */
#define RECORD_AT 4
#define RECORD_SIZE 120
static uint8_t s_record[RECORD_SIZE];
static bool s_haveRecord;

/* --- the settings --- */

static struct Settings {
    int picture = PICTURE_SHARP;
    int screen = SCREEN_4_3;
    int hqMusic = 1;   /* the CD's stereo 44.1 kHz, or the console's mono 22 kHz */
    int gaussian = 0;  /* the sound chip's interpolation, or linear */
    int crossOnA = 1;  /* A is Cross (and B Circle), or the buttons where the PlayStation has them */
} s_settings;

static void LoadSettings()
{
    FILE* f = fopen(VIB_DIR "/settings.ini", "r");
    if (f == nullptr) {
        return;
    }
    char key[64];
    int value;
    while (fscanf(f, " %63[^=]=%d", key, &value) == 2) {
        if (!strcmp(key, "picture")) s_settings.picture = value;
        else if (!strcmp(key, "screen")) s_settings.screen = value;
        else if (!strcmp(key, "hq_music")) s_settings.hqMusic = value;
        else if (!strcmp(key, "gaussian")) s_settings.gaussian = value;
        else if (!strcmp(key, "cross_on_a")) s_settings.crossOnA = value;
    }
    fclose(f);
}

static void SaveSettings()
{
    FILE* f = fopen(VIB_DIR "/settings.ini", "w");
    if (f == nullptr) {
        return;
    }
    fprintf(f, "picture=%d\nscreen=%d\nhq_music=%d\ngaussian=%d\ncross_on_a=%d\n", s_settings.picture,
            s_settings.screen, s_settings.hqMusic, s_settings.gaussian, s_settings.crossOnA);
    fclose(f);
}

/* the game's record, kept on the SD card when it changes (the console forgot it) */
static void KeepRecord()
{
    if (s_mem == nullptr) {
        return;
    }
    const uint8_t* record = s_mem + s_loaderAddr + RECORD_AT;
    int32_t saved;
    memcpy(&saved, record, 4);
    if (!saved || (s_haveRecord && !memcmp(record, s_record, RECORD_SIZE))) {
        return;
    }
    memcpy(s_record, record, RECORD_SIZE);
    s_haveRecord = true;
    if (FILE* f = fopen(VIB_DIR "/record.bin", "wb")) {
        fwrite(s_record, 1, RECORD_SIZE, f);
        fclose(f);
    }
}

static void LoadRecord()
{
    if (FILE* f = fopen(VIB_DIR "/record.bin", "rb")) {
        s_haveRecord = fread(s_record, 1, RECORD_SIZE, f) == RECORD_SIZE;
        fclose(f);
    }
}

/* --- the drive --- */

static Disc* s_gameDisc;
static Disc* s_disc;        /* in the drive */
static int s_lid = 0;       /* 0 closed with a disc, 1 open, 2 closed and empty */
static int s_changes = 1;   /* discs put in so far */
static Disc* s_nextDisc;    /* to go in when the lid closes */
static uint64_t s_lidCloseAt;

static uint64_t NowMs()
{
    return armTicksToNs(armGetSystemTick()) / 1000000;
}

/* the lid opened, `disc` put in (null: none), the lid closed in a moment */
static void SwapDisc(Disc* disc)
{
    if (s_disc != nullptr && s_disc != s_gameDisc && s_disc != disc) {
        delete s_disc;
    }
    if (s_nextDisc != nullptr && s_nextDisc != s_gameDisc && s_nextDisc != disc) {
        delete s_nextDisc;
    }
    s_disc = nullptr;
    s_lid = 1;
    s_nextDisc = disc;
    s_lidCloseAt = NowMs() + 1500;
}

static void UpdateLid()
{
    if (s_lid == 1 && NowMs() >= s_lidCloseAt) {
        s_disc = s_nextDisc;
        s_nextDisc = nullptr;
        if (s_disc != nullptr) {
            s_changes++;
            s_lid = 0;
        } else {
            s_lid = 2;
        }
    }
}

/* --- the sound --- */

static SDL_AudioDeviceID s_audio;

/* --- the controller --- */

static PadState s_pad;
static u64 s_held, s_down;
static bool s_comboHeld; /* Minus and Plus opened the menu: kept from the game until let go */

enum {
    PS_SELECT = 1 << 0, PS_L3 = 1 << 1, PS_R3 = 1 << 2, PS_START = 1 << 3,
    PS_UP = 1 << 4, PS_RIGHT = 1 << 5, PS_DOWN = 1 << 6, PS_LEFT = 1 << 7,
    PS_L2 = 1 << 8, PS_R2 = 1 << 9, PS_L1 = 1 << 10, PS_R1 = 1 << 11,
    PS_TRIANGLE = 1 << 12, PS_CIRCLE = 1 << 13, PS_CROSS = 1 << 14, PS_SQUARE = 1 << 15,
};

static int PlayStationButtons(u64 held)
{
    int b = 0;
    if (held & (HidNpadButton_Up | HidNpadButton_StickLUp)) b |= PS_UP;
    if (held & (HidNpadButton_Down | HidNpadButton_StickLDown)) b |= PS_DOWN;
    if (held & (HidNpadButton_Left | HidNpadButton_StickLLeft)) b |= PS_LEFT;
    if (held & (HidNpadButton_Right | HidNpadButton_StickLRight)) b |= PS_RIGHT;
    if (s_settings.crossOnA) {
        if (held & HidNpadButton_A) b |= PS_CROSS;
        if (held & HidNpadButton_B) b |= PS_CIRCLE;
    } else {
        if (held & HidNpadButton_B) b |= PS_CROSS;
        if (held & HidNpadButton_A) b |= PS_CIRCLE;
    }
    if (held & HidNpadButton_X) b |= PS_TRIANGLE;
    if (held & HidNpadButton_Y) b |= PS_SQUARE;
    if (held & HidNpadButton_L) b |= PS_L1;
    if (held & HidNpadButton_R) b |= PS_R1;
    if (held & HidNpadButton_ZL) b |= PS_L2;
    if (held & HidNpadButton_ZR) b |= PS_R2;
    if (held & HidNpadButton_StickL) b |= PS_L3;
    if (held & HidNpadButton_StickR) b |= PS_R3;
    if (held & HidNpadButton_Plus) b |= PS_START;
    if (held & HidNpadButton_Minus) b |= PS_SELECT;
    return b;
}

/* --- the host's menu --- */

enum { MENU_CLOSED, MENU_MAIN, MENU_DISCS };
static int s_menu = MENU_CLOSED;
static int s_cursor;
static std::vector<Album> s_albums;
static uint64_t s_hintUntil;
static std::string s_status;
static uint64_t s_statusUntil;

static void Quit();
static void Render();

static void ApplySettings()
{
    if (s_instance != nullptr) {
        s_module->setHqMusic(s_instance, s_settings.hqMusic);
        s_module->setGaussian(s_instance, s_settings.gaussian);
    }
    SaveSettings();
}

static std::string DriveText()
{
    if (s_lid == 1) {
        return s_nextDisc ? "changing to " + s_nextDisc->label + "..." : "opening...";
    }
    if (s_lid == 2 || s_disc == nullptr) {
        return "empty";
    }
    return s_disc == s_gameDisc ? "Vib-Ribbon" : s_disc->label + " (music)";
}

static std::vector<std::string> MainItems()
{
    return {
        "Disc in the drive: " + DriveText(),
        std::string("Picture: ") + (s_settings.picture == PICTURE_SHARP ? "sharp lines" : "PlayStation (512 x 288)"),
        std::string("Screen: ") + (s_settings.screen == SCREEN_4_3 ? "4:3" : "16:9 (stretched)"),
        std::string("Music: ") + (s_settings.hqMusic ? "as on the CD (stereo, 44.1 kHz)" : "as the PlayStation played it (mono, 22 kHz)"),
        std::string("Sounds: ") + (s_settings.gaussian ? "PlayStation (Gaussian)" : "smooth (linear)"),
        std::string("Buttons: ") + (s_settings.crossOnA ? "A is Cross, B is Circle" : "B is Cross, A is Circle (PlayStation places)"),
        "Back to the game",
        "Quit",
    };
}

static std::vector<std::string> DiscItems()
{
    std::vector<std::string> items = { "Vib-Ribbon (the game's disc)" };
    for (const Album& a : s_albums) {
        items.push_back("Music: " + a.name + " (" + std::to_string(std::min<size_t>(a.files.size(), 99)) + " tracks)");
    }
    items.push_back("No disc");
    return items;
}

static void MeasureProgress(int done, int of)
{
    VideoDrawFrame(s_settings.picture, s_settings.screen);
    VideoDim(200);
    char text[96];
    snprintf(text, sizeof(text), "Reading the music: track %d of %d...", done + 1, of);
    VideoText(640 - VideoTextWidth(text, 32) / 2, 344, text, 0xFFFFFF, 32);
    VideoPresent();
}

static void Status(const std::string& text)
{
    s_status = text;
    s_statusUntil = NowMs() + 4000;
}

static void MenuInput()
{
    std::vector<std::string> items = s_menu == MENU_MAIN ? MainItems() : DiscItems();
    int count = (int)items.size();
    if (s_down & (HidNpadButton_Up | HidNpadButton_StickLUp)) {
        s_cursor = (s_cursor + count - 1) % count;
    }
    if (s_down & (HidNpadButton_Down | HidNpadButton_StickLDown)) {
        s_cursor = (s_cursor + 1) % count;
    }
    bool left = s_down & (HidNpadButton_Left | HidNpadButton_StickLLeft);
    bool right = s_down & (HidNpadButton_Right | HidNpadButton_StickLRight);
    bool accept = s_down & HidNpadButton_A;
    bool back = s_down & HidNpadButton_B;
    if (s_menu == MENU_DISCS) {
        if (back) {
            s_menu = MENU_MAIN;
            s_cursor = 0;
        } else if (accept) {
            if (s_cursor == 0) {
                SwapDisc(s_gameDisc);
            } else if (s_cursor == count - 1) {
                SwapDisc(nullptr);
            } else {
                Disc* disc = AudioDisc(s_albums[s_cursor - 1], MeasureProgress);
                if (disc == nullptr) {
                    Status("None of the files in \"" + s_albums[s_cursor - 1].name + "\" can be read.");
                    return;
                }
                SwapDisc(disc);
            }
            s_menu = MENU_CLOSED;
        }
        return;
    }
    if (back || (s_down & HidNpadButton_Plus)) {
        s_menu = MENU_CLOSED;
        return;
    }
    switch (s_cursor) {
    case 0:
        if (accept) {
            s_albums = ScanMusic();
            s_menu = MENU_DISCS;
            s_cursor = 0;
        }
        break;
    case 1:
        if (accept || left || right) {
            s_settings.picture ^= 1;
            ApplySettings();
        }
        break;
    case 2:
        if (accept || left || right) {
            s_settings.screen ^= 1;
            ApplySettings();
        }
        break;
    case 3:
        if (accept || left || right) {
            s_settings.hqMusic ^= 1;
            ApplySettings();
        }
        break;
    case 4:
        if (accept || left || right) {
            s_settings.gaussian ^= 1;
            ApplySettings();
        }
        break;
    case 5:
        if (accept || left || right) {
            s_settings.crossOnA ^= 1;
            ApplySettings();
        }
        break;
    case 6:
        if (accept) {
            s_menu = MENU_CLOSED;
        }
        break;
    case 7:
        if (accept) {
            Quit();
        }
        break;
    }
}

static void DrawMenu()
{
    VideoDim(190);
    const char* title = s_menu == MENU_MAIN ? "Vib-Ribbon" : "Put a disc in the drive";
    VideoText(120, 70, title, 0xFFFFFF, 48);
    std::vector<std::string> items = s_menu == MENU_MAIN ? MainItems() : DiscItems();
    int first = std::max(0, std::min(s_cursor - 6, (int)items.size() - 12));
    for (int i = first; i < (int)items.size() && i < first + 12; i++) {
        int y = 150 + (i - first) * 40;
        if (i == s_cursor) {
            VideoRect(100, y - 4, 1080, 40, 0xFFFFFF, 40);
        }
        VideoText(130, y, items[i].c_str(), i == s_cursor ? 0xFFFFFF : 0xA0A0A0, 30);
    }
    const char* help = s_menu == MENU_MAIN
        ? "A: choose   Left/Right: change   B or Plus: back to the game"
        : s_albums.empty() ? "Put folders of music (MP3, FLAC, OGG, WAV) in /switch/vibribbon/music.   B: back"
                           : "A: put it in   B: back   (folders of music in /switch/vibribbon/music)";
    VideoText(120, 640, help, 0x808080, 24);
}

/* the frame kept, and the menu or the hints over it */
static void Render()
{
    VideoDrawFrame(s_settings.picture, s_settings.screen);
    uint64_t now = NowMs();
    if (s_menu != MENU_CLOSED) {
        DrawMenu();
    } else if (now < s_statusUntil) {
        VideoRect(0, 660, 1280, 60, 0, 160);
        VideoText(24, 674, s_status.c_str(), 0xFFFFFF, 26);
    } else if (now < s_hintUntil) {
        VideoText(24, 680, "Minus + Plus: discs and settings", 0x909090, 24);
    }
    VideoPresent();
}

/* the system's and the controller's events, the menu's input, the lid */
static void Pump()
{
    if (!appletMainLoop()) {
        Quit();
    }
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        if (e.type == SDL_QUIT) {
            Quit();
        }
    }
    padUpdate(&s_pad);
    s_held = padGetButtons(&s_pad);
    s_down = padGetButtonsDown(&s_pad);
    UpdateLid();
    const u64 combo = HidNpadButton_Minus | HidNpadButton_Plus;
    if ((s_held & combo) == combo && (s_down & combo)) {
        if (s_menu == MENU_CLOSED) {
            s_menu = MENU_MAIN;
            s_cursor = 0;
            s_comboHeld = true;
            return;
        }
    }
    if (s_comboHeld) {
        if (!(s_held & combo)) {
            s_comboHeld = false;
        }
        s_down &= ~combo;
    }
    if (s_menu != MENU_CLOSED) {
        MenuInput();
    }
}

static void Quit()
{
    KeepRecord();
    Log("quit\n");
    if (s_audio) {
        SDL_CloseAudioDevice(s_audio);
    }
    VideoQuit();
    SDL_Quit();
    if (s_log) {
        fclose(s_log);
    }
    exit(0);
}

/* --- the fibers: contexts on stacks of their own, switched on the main thread --- */

struct NxContext {
    uint64_t x[12]; /* x19-x30 */
    uint64_t sp;
    uint64_t d[8];
};

extern "C" void nx_context_switch(NxContext* from, const NxContext* to);
extern "C" void nx_context_start(void);

#define MAX_FIBERS 5
#define FIBER_STACK (1024 * 1024)

static struct {
    NxContext context;
    void* stack;
} s_fibers[MAX_FIBERS];

extern "C" void nx_fiber_main(uint64_t id)
{
    s_module->fiberRun(s_instance, (u32)id);
    Log("fiber %d returned\n", (int)id);
    abort();
}

static void FreeFibers()
{
    for (int i = 1; i < MAX_FIBERS; i++) {
        free(s_fibers[i].stack);
        s_fibers[i].stack = nullptr;
    }
}

/* --- the calls of the executables to the page (psx.h) --- */

extern "C" {

void w2c_env_js_present(struct w2c_env*, u32 rgba, u32 w, u32 h, u32 ops, u32 n, u32 fallback, u32 vram)
{
    VideoSetFrame(s_mem + rgba, (int)w, (int)h, ops ? (const int32_t*)(s_mem + ops) : nullptr, (int)n, (int)fallback);
    static int s_frames;
    if (++s_frames % 50 == 0) {
        KeepRecord();
    }
    Pump();
    Render();
}

void w2c_env_js_audio_push(struct w2c_env*, u32 samples, u32 frames)
{
    if (s_audio) {
        SDL_QueueAudio(s_audio, s_mem + samples, frames * 4);
    }
}

u32 w2c_env_js_audio_queued(struct w2c_env*)
{
    return s_audio ? SDL_GetQueuedAudioSize(s_audio) / 4 : 0;
}

f64 w2c_env_js_now(struct w2c_env*)
{
    return armTicksToNs(armGetSystemTick()) / 1000000.0;
}

u32 w2c_env_js_fast(struct w2c_env*)
{
    return 0;
}

u32 w2c_env_js_paused(struct w2c_env*)
{
    return s_menu != MENU_CLOSED;
}

void w2c_env_js_sleep(struct w2c_env*, u32 ms)
{
    Pump();
    if (s_menu != MENU_CLOSED) {
        Render();
    }
    if (ms > 0) {
        svcSleepThread((int64_t)ms * 1000000);
    }
}

u32 w2c_env_js_cd_read(struct w2c_env*, u32 lba, u32 dest)
{
    if (s_lid != 0 || s_disc == nullptr) {
        return 0;
    }
    return s_disc->raw((int)lba, s_mem + dest);
}

void w2c_env_js_cd_wait(struct w2c_env*, u32 lba) {}

u32 w2c_env_js_data_read(struct w2c_env*, u32 lba, u32 dest)
{
    return s_gameDisc->data((int)lba, s_mem + dest) ? 1 : 0;
}

u32 w2c_env_js_cd_state(struct w2c_env*)
{
    return s_lid;
}

u32 w2c_env_js_cd_changes(struct w2c_env*)
{
    return s_changes;
}

u32 w2c_env_js_cd_toc(struct w2c_env*, u32 starts, u32 max)
{
    std::vector<int> toc = s_lid == 0 && s_disc ? s_disc->toc() : std::vector<int> { 0 };
    int n = std::min((int)toc.size() - 1, (int)max);
    int32_t* out = (int32_t*)(s_mem + starts);
    for (int i = 0; i < n; i++) {
        out[i] = toc[i];
    }
    out[n] = toc.back();
    return n;
}

u32 w2c_env_js_pad(struct w2c_env*, u32 port)
{
    if (port != 0 || s_menu != MENU_CLOSED) {
        return 0;
    }
    u64 held = s_held;
    if (s_comboHeld) {
        held &= ~(u64)(HidNpadButton_Minus | HidNpadButton_Plus);
    }
    return PlayStationButtons(held);
}

void w2c_env_js_menu(struct w2c_env*, u32, u32, u32, u32, u32, u32, u32) {}
void w2c_env_js_model(struct w2c_env*, u32, u32) {}
void w2c_env_js_object(struct w2c_env*, u32, u32, u32, u32, u32, u32) {}

void w2c_env_js_main_done(struct w2c_env*, u32 status)
{
    s_loaderData.assign(s_mem + s_loaderAddr, s_mem + s_loaderAddr + s_module->loaderDataSize(s_instance));
    s_mainDone = true;
}

void w2c_env_nx_fiber_create(struct w2c_env*, u32 id)
{
    if (id == 0 || id >= MAX_FIBERS) {
        return;
    }
    free(s_fibers[id].stack);
    s_fibers[id].stack = memalign(16, FIBER_STACK);
    NxContext& c = s_fibers[id].context;
    memset(&c, 0, sizeof(c));
    c.x[0] = id;                                   /* x19: nx_context_start's argument */
    c.x[11] = (uint64_t)(uintptr_t)nx_context_start; /* x30: where the switch returns */
    c.sp = ((uint64_t)(uintptr_t)s_fibers[id].stack + FIBER_STACK) & ~15ull;
}

void w2c_env_nx_fiber_destroy(struct w2c_env*, u32 id)
{
    if (id > 0 && id < MAX_FIBERS) {
        free(s_fibers[id].stack);
        s_fibers[id].stack = nullptr;
    }
}

void w2c_env_nx_fiber_switch(struct w2c_env*, u32 from, u32 to)
{
    if (from >= MAX_FIBERS || to >= MAX_FIBERS) {
        return;
    }
    nx_context_switch(&s_fibers[from].context, &s_fibers[to].context);
}

/* WASI: what the C library of the executables asks for */

u32 w2c_wasi__snapshot__preview1_fd_write(struct w2c_wasi__snapshot__preview1*, u32 fd, u32 iovs, u32 count, u32 written)
{
    u32 total = 0;
    for (u32 i = 0; i < count; i++) {
        u32 buf, len;
        memcpy(&buf, s_mem + iovs + i * 8, 4);
        memcpy(&len, s_mem + iovs + i * 8 + 4, 4);
        if (s_log) {
            fwrite(s_mem + buf, 1, len, s_log);
        }
        total += len;
    }
    if (s_log) {
        fflush(s_log);
    }
    memcpy(s_mem + written, &total, 4);
    return 0;
}

u32 w2c_wasi__snapshot__preview1_fd_close(struct w2c_wasi__snapshot__preview1*, u32 fd)
{
    return 0;
}

u32 w2c_wasi__snapshot__preview1_fd_seek(struct w2c_wasi__snapshot__preview1*, u32 fd, u64 offset, u32 whence, u32 result)
{
    return 70; /* ESPIPE */
}

void w2c_wasi__snapshot__preview1_proc_exit(struct w2c_wasi__snapshot__preview1*, u32 code)
{
    Log("%s: exit(%u)\n", s_module->name, code);
    longjmp(s_exitJump, 1);
}

} /* extern "C" */

/* --- the machine --- */

/* a message on the screen until Plus is pressed, then the end */
static void Fail(const std::string& message)
{
    Log("%s\n", message.c_str());
    for (;;) {
        Pump();
        VideoDrawFrame(s_settings.picture, s_settings.screen);
        int y = 200;
        size_t start = 0;
        while (start <= message.size()) {
            size_t end = message.find('\n', start);
            std::string line = message.substr(start, end == std::string::npos ? std::string::npos : end - start);
            VideoText(100, y, line.c_str(), 0xFFFFFF, 30);
            y += 44;
            if (end == std::string::npos) {
                break;
            }
            start = end + 1;
        }
        VideoText(100, 620, "Press Plus to quit.", 0x909090, 26);
        VideoPresent();
        if (s_down & HidNpadButton_Plus) {
            Quit();
        }
        svcSleepThread(16000000);
    }
}

/* runs the title, the game or the kiosk to its end; the one its LoaderData names next */
static int RunExecutable(int which)
{
    const ModuleOps& m = s_modules[which];
    Log("--- %s ---\n", m.name);
    s_module = &m;
    s_instance = calloc(1, m.size);
    m.instantiate(s_instance);
    s_mem = m.memory(s_instance)->data;
    s_mainDone = false;

    volatile wasm_rt_trap_t trap = WASM_RT_TRAP_NONE;
    if (setjmp(s_exitJump) == 0) {
        trap = (wasm_rt_trap_t)wasm_rt_impl_try();
        if (trap == WASM_RT_TRAP_NONE) {
            m.initialize(s_instance);
            m.setHqMusic(s_instance, s_settings.hqMusic);
            m.setGaussian(s_instance, s_settings.gaussian);
            s_loaderAddr = m.loaderData(s_instance);
            if (!s_loaderData.empty()) {
                memcpy(s_mem + s_loaderAddr, s_loaderData.data(), s_loaderData.size());
                m.loaderRestored(s_instance);
                /* the record kept from before, if the game has none yet */
                int32_t saved;
                memcpy(&saved, s_loaderData.data() + RECORD_AT, 4);
                if (!saved && s_haveRecord) {
                    memcpy(s_mem + s_loaderAddr + RECORD_AT, s_record, RECORD_SIZE);
                }
            }
            m.bootMain(s_instance);
        }
    }
    if (trap != WASM_RT_TRAP_NONE) {
        Fail(std::string("The ") + m.name + " stopped: " + wasm_rt_strerror(trap) + ".\nThe log is in /switch/vibribbon/vib.log.");
    }
    if (!s_mainDone) {
        s_loaderData.assign(s_mem + s_loaderAddr, s_mem + s_loaderAddr + m.loaderDataSize(s_instance));
    }
    KeepRecord();
    FreeFibers();
    m.free(s_instance);
    free(s_instance);
    s_instance = nullptr;
    s_mem = nullptr;
    int32_t next;
    memcpy(&next, s_loaderData.data(), 4);
    return next >= 0 && next <= 2 ? next : 0;
}

int main(int argc, char** argv)
{
    mkdir(VIB_DIR, 0777);
    s_log = fopen(VIB_DIR "/vib.log", "w");
    Log("Vib-Ribbon for the Switch\n");

    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&s_pad);
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO) < 0) {
        Log("SDL: %s\n", SDL_GetError());
        return 1;
    }
    if (!VideoInit()) {
        return 1;
    }
    SDL_AudioSpec want = {}, have;
    want.freq = 44100;
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    want.samples = 1024;
    s_audio = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
    if (s_audio) {
        SDL_PauseAudioDevice(s_audio, 0);
    } else {
        Log("audio: %s\n", SDL_GetError());
    }
    LoadSettings();
    LoadRecord();

    std::string cue = FindCue(VIB_DIR);
    if (cue.empty()) {
        Fail("No disc image found.\n\nPut your Vib-Ribbon disc image (PAL, SCES-02873), its .cue\n"
             "and its .bin files, in /switch/vibribbon on the SD card.");
    }
    std::string error;
    s_gameDisc = DiscFromCue(cue, error);
    if (s_gameDisc == nullptr) {
        Fail(error);
    }
    Log("disc: %s, %d tracks\n", cue.c_str(), (int)s_gameDisc->tracks.size());
    s_disc = s_gameDisc;
    s_hintUntil = NowMs() + 8000;

    wasm_rt_init();
    int next = 0;
    for (;;) {
        next = RunExecutable(next);
    }
}
