/*
 * The Switch's host: the machine of port/web/vib.js. It runs the title, the
 * game and the kiosk in turn (each a WebAssembly module made C by wasm2c,
 * instantiated afresh as the loader loaded each executable), with the
 * LoaderData they hand on; it answers their calls to the page (psx.h's js_*)
 * with the screen, the sound, the controller and the discs, putting in the
 * disc each of the game's screens asks for.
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

/* --- the settings (settings.ini, if there is one: the defaults otherwise) --- */

static struct Settings {
    int picture = PICTURE_SHARP;
    int screen = SCREEN_16_9;
    int hqMusic = 1;   /* the CD's stereo 44.1 kHz, or the console's mono 22 kHz */
    int gaussian = 0;  /* the sound chip's interpolation, or linear */
    int crossOnA = 1;  /* A Cross and B Triangle (the Switch's confirm and back), or the buttons where the PlayStation has them */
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
        /* the Switch's ways: A confirms (Cross), B goes back (Triangle, in the European version) */
        if (held & HidNpadButton_A) b |= PS_CROSS;
        if (held & HidNpadButton_B) b |= PS_TRIANGLE;
        if (held & HidNpadButton_X) b |= PS_CIRCLE;
    } else {
        /* where the PlayStation has them */
        if (held & HidNpadButton_B) b |= PS_CROSS;
        if (held & HidNpadButton_A) b |= PS_CIRCLE;
        if (held & HidNpadButton_X) b |= PS_TRIANGLE;
    }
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

/* --- the discs, put in as the game's screens ask for them --- */

/* Title::Screen, as the menus report it (Menu.h's port_menu_screen) */
enum {
    SCREEN_ALERT_VIB_CD_IN = 7,   /* "put the vib-ribbon CD in" */
    SCREEN_ALERT_AUDIO_CD_IN = 8, /* "put a music CD in" */
};

static int s_screen = -1;
static std::string s_status;
static uint64_t s_statusUntil;

static void Status(const std::string& text)
{
    s_status = text;
    s_statusUntil = NowMs() + 6000;
}

static void MeasureProgress(int done, int of)
{
    char text[96];
    snprintf(text, sizeof(text), "Читаю музику: %d / %d", done + 1, of);
    VideoDrawFrame(s_settings.picture, s_settings.screen);
    VideoRect(0, 0, 1280, 720, 0, 215);
    VideoText(80, 340, text, 0xFFFFFF, 32);
    VideoPresent();
}

/* the folder the picker starts in: where it was last, or VIB_DIR/music, or the card's root */
#define MUSIC_DIR_FILE VIB_DIR "/music_dir.txt"

static std::string MusicStartDir()
{
    char line[1024] = "";
    if (FILE* f = fopen(MUSIC_DIR_FILE, "r")) {
        if (fgets(line, sizeof(line), f)) {
            line[strcspn(line, "\r\n")] = 0;
        }
        fclose(f);
    }
    for (std::string dir : { std::string(line), std::string(VIB_DIR "/music") }) {
        struct stat st;
        if (!dir.empty() && stat(dir.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
            return dir;
        }
    }
    return "sdmc:/";
}

/* the tracks chosen, as an audio CD put in the drive */
static void InsertMusic(const std::vector<std::string>& files)
{
    if (FILE* f = fopen(MUSIC_DIR_FILE, "w")) {
        fprintf(f, "%s\n", PickerDir().c_str());
        fclose(f);
    }
    Album album;
    album.name = files.size() == 1 ? files[0].substr(files[0].rfind('/') + 1) : PickerDir().substr(PickerDir().rfind('/') + 1);
    album.files = files;
    Disc* disc = AudioDisc(album, MeasureProgress);
    if (disc == nullptr) {
        Status("Ці файли не вдалося прочитати.");
        return;
    }
    Log("music: %d files from %s\n", (int)files.size(), PickerDir().c_str());
    SwapDisc(disc);
}

static void OnScreen(int screen)
{
    /* (its "change the music" screen leads to this one; it is also passed on the way to a course) */
    if (screen == SCREEN_ALERT_AUDIO_CD_IN) {
        if (s_lid != 1 && !PickerIsOpen()) {
            PickerOpen(MusicStartDir());
        }
    } else if (screen == SCREEN_ALERT_VIB_CD_IN) {
        if (s_disc != s_gameDisc && !(s_lid == 1 && s_nextDisc == s_gameDisc)) {
            SwapDisc(s_gameDisc);
        }
    }
}

static void Quit();

/* the frame kept, and the picker or a message over it */
static void Render()
{
    VideoDrawFrame(s_settings.picture, s_settings.screen);
    PickerDraw();
    if (NowMs() < s_statusUntil) {
        VideoRect(0, 660, 1280, 60, 0, 160);
        VideoText(24, 674, s_status.c_str(), 0xFFFFFF, 26);
    }
    VideoPresent();
}

/* the buttons that closed the picker: kept from the game until let go (the sticks' directions aside) */
static const u64 STICK_DIRECTIONS = HidNpadButton_StickLLeft | HidNpadButton_StickLRight | HidNpadButton_StickLUp |
    HidNpadButton_StickLDown | HidNpadButton_StickRLeft | HidNpadButton_StickRRight | HidNpadButton_StickRUp | HidNpadButton_StickRDown;
static bool s_padHeldBack;

/* the system's and the controller's events, the picker, the lid */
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
    if (PickerIsOpen()) {
        std::vector<std::string> files;
        int result = PickerInput(s_held, s_down, files);
        if (result != PICKER_NONE) {
            s_padHeldBack = true;
        }
        if (result == PICKER_INSERT) {
            InsertMusic(files);
        }
    } else if (s_padHeldBack && !(s_held & ~STICK_DIRECTIONS)) {
        s_padHeldBack = false;
    }
    UpdateLid();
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
    return PickerIsOpen();
}

void w2c_env_js_sleep(struct w2c_env*, u32 ms)
{
    Pump();
    if (PickerIsOpen()) {
        /* (the game waits in a loop while it is paused: the picker at the screen's pace) */
        Render();
        ms = ms > 8 ? 8 : ms;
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
    if (port != 0 || PickerIsOpen() || s_padHeldBack) {
        return 0;
    }
    return PlayStationButtons(s_held);
}

void w2c_env_js_menu(struct w2c_env*, u32 screen, u32, u32, u32, u32, u32, u32)
{
    if ((int)screen != s_screen) {
        s_screen = (int)screen;
        OnScreen(s_screen);
    }
}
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
    /* the English version in Ukrainian */
    if (R_SUCCEEDED(romfsInit())) {
        UaInit(s_gameDisc, "romfs:/ua.bin");
        romfsExit();
    }
    s_disc = s_gameDisc;

    wasm_rt_init();
    int next = 0;
    for (;;) {
        next = RunExecutable(next);
    }
}
