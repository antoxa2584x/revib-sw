/*
 * The Switch build's executables (wasm2c's C) run on Linux without a screen,
 * as fast as they go, for testing (port/tools/run.mjs does the same for the
 * web's): the host's calls, the discs of port/nx/host/disc.cpp, fibers with
 * ucontext. Pictures of given frames are written as PPM files, buttons
 * pressed on given frames.
 *
 *   headless <disc.cue> <frames> <out dir> [ua=<ua.bin>] [music=<dir>] [frame:buttons ...]
 *
 * `buttons` is the PlayStation's bits in hex (psx.h's js_pad); a picture is
 * written every 50 frames.
 */
#include <setjmp.h>
#include <stdarg.h>
#include <string.h>
#include <malloc.h>
#include <ucontext.h>
#include <algorithm>
#include <map>

#include "../host/host.h"

extern "C" {
#include "title.h"
#include "game.h"
#include "kiosk.h"
#include "wasm-rt-exceptions.h"
#include "wasm-rt-impl.h"
}

struct w2c_env { int unused; };
struct w2c_wasi__snapshot__preview1 { int unused; };
static w2c_env s_env;
static w2c_wasi__snapshot__preview1 s_wasi;

void Log(const char* format, ...)
{
    va_list args;
    va_start(args, format);
    vfprintf(stdout, format, args);
    va_end(args);
    fflush(stdout);
}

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
    }

static const ModuleOps s_modules[3] = { MODULE(title), MODULE(game), MODULE(kiosk) };
static const ModuleOps* s_module;
static void* s_instance;
static uint8_t* s_mem;
static u32 s_loaderAddr;
static std::vector<uint8_t> s_loaderData;
static jmp_buf s_exitJump;

static Disc* s_gameDisc;
static Disc* s_disc;          /* in the drive */
static int s_lid, s_changes = 1, s_lidCloseFrame;
static Disc* s_nextDisc;
static std::string s_music;   /* a folder of music, put in as the host does when the game asks */
static int s_screen = -1;
static int s_frame, s_frames;
static std::string s_out;
static std::map<int, int> s_buttons;
static int s_held;
static long s_audioFrames;

static void Picture(const uint8_t* rgba, int w, int h)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/frame%05d.ppm", s_out.c_str(), s_frame);
    FILE* f = fopen(path, "wb");
    fprintf(f, "P6 %d %d 255\n", w, h);
    for (int i = 0; i < w * h; i++) {
        fwrite(rgba + i * 4, 1, 3, f);
    }
    fclose(f);
}


/* the disc the game's screen asks for (main.cpp's OnScreen), the lid open for 75 frames */
static void Swap(Disc* disc)
{
    Log("frame %d: lid opens, %s goes in\n", s_frame, disc ? disc->label.c_str() : "nothing");
    s_lid = 1;
    s_disc = nullptr;
    s_nextDisc = disc;
    s_lidCloseFrame = s_frame + 75;
}

static void OnScreen(int screen)
{
    Log("frame %d: screen %d\n", s_frame, screen);
    if ((screen == 5 || screen == 8) && s_lid != 1 && !s_music.empty()) {
        Album album;
        album.name = "music";
        album.dir = s_music;
        for (const Album& a : ScanMusicIn(s_music)) {
            for (const std::string& f : a.files) {
                album.files.push_back(a.dir == s_music ? f : a.dir.substr(s_music.size() + 1) + "/" + f);
            }
        }
        if (Disc* disc = AudioDisc(album, nullptr)) {
            Swap(disc);
        }
    } else if (screen == 7 && s_disc != s_gameDisc && s_nextDisc != s_gameDisc) {
        Swap(s_gameDisc);
    }
}
/* fibers */
static ucontext_t s_contexts[5];
static void* s_stacks[5];

static void FiberMain(int id)
{
    s_module->fiberRun(s_instance, id);
    abort();
}

extern "C" {

void w2c_env_js_present(struct w2c_env*, u32 rgba, u32 w, u32 h, u32 ops, u32 n, u32 fallback, u32 vram)
{
    if (s_frame % 50 == 0) {
        Picture(s_mem + rgba, w, h);
    }
    s_frame++;
    if (s_lid == 1 && s_frame >= s_lidCloseFrame) {
        s_disc = s_nextDisc;
        s_lid = s_disc ? 0 : 2;
        s_changes += s_disc != nullptr;
    }
    auto it = s_buttons.find(s_frame);
    if (it != s_buttons.end()) {
        s_held = it->second;
    }
    if (s_frame >= s_frames) {
        Log("%d frames, %ld frames of sound\n", s_frame, s_audioFrames);
        exit(0);
    }
}
void w2c_env_js_audio_push(struct w2c_env*, u32, u32 frames) { s_audioFrames += frames; }
u32 w2c_env_js_audio_queued(struct w2c_env*) { return 0; }
f64 w2c_env_js_now(struct w2c_env*) { return s_frame * 20.0; }
u32 w2c_env_js_fast(struct w2c_env*) { return 1; }
u32 w2c_env_js_paused(struct w2c_env*) { return 0; }
void w2c_env_js_sleep(struct w2c_env*, u32) {}
u32 w2c_env_js_cd_read(struct w2c_env*, u32 lba, u32 dest) { return s_lid == 0 && s_disc ? s_disc->raw((int)lba, s_mem + dest) : 0; }
void w2c_env_js_cd_wait(struct w2c_env*, u32) {}
u32 w2c_env_js_data_read(struct w2c_env*, u32 lba, u32 dest) { return s_gameDisc->data((int)lba, s_mem + dest) ? 1 : 0; }
u32 w2c_env_js_cd_state(struct w2c_env*) { return s_lid; }
u32 w2c_env_js_cd_changes(struct w2c_env*) { return s_changes; }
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
u32 w2c_env_js_pad(struct w2c_env*, u32 port) { return port == 0 ? s_held : 0; }
void w2c_env_js_menu(struct w2c_env*, u32 screen, u32, u32, u32, u32, u32, u32)
{
    if ((int)screen != s_screen) {
        s_screen = (int)screen;
        OnScreen(s_screen);
    }
}
void w2c_env_js_model(struct w2c_env*, u32, u32) {}
void w2c_env_js_object(struct w2c_env*, u32, u32, u32, u32, u32, u32) {}
void w2c_env_js_main_done(struct w2c_env*, u32)
{
    s_loaderData.assign(s_mem + s_loaderAddr, s_mem + s_loaderAddr + s_module->loaderDataSize(s_instance));
}
void w2c_env_nx_fiber_create(struct w2c_env*, u32 id)
{
    free(s_stacks[id]);
    s_stacks[id] = malloc(1 << 20);
    getcontext(&s_contexts[id]);
    s_contexts[id].uc_stack.ss_sp = s_stacks[id];
    s_contexts[id].uc_stack.ss_size = 1 << 20;
    s_contexts[id].uc_link = nullptr;
    makecontext(&s_contexts[id], (void (*)())FiberMain, 1, (int)id);
}
void w2c_env_nx_fiber_destroy(struct w2c_env*, u32 id)
{
    free(s_stacks[id]);
    s_stacks[id] = nullptr;
}
void w2c_env_nx_fiber_switch(struct w2c_env*, u32 from, u32 to)
{
    swapcontext(&s_contexts[from], &s_contexts[to]);
}
u32 w2c_wasi__snapshot__preview1_fd_write(struct w2c_wasi__snapshot__preview1*, u32 fd, u32 iovs, u32 count, u32 written)
{
    u32 total = 0;
    for (u32 i = 0; i < count; i++) {
        u32 buf, len;
        memcpy(&buf, s_mem + iovs + i * 8, 4);
        memcpy(&len, s_mem + iovs + i * 8 + 4, 4);
        fwrite(s_mem + buf, 1, len, stdout);
        total += len;
    }
    memcpy(s_mem + written, &total, 4);
    return 0;
}
u32 w2c_wasi__snapshot__preview1_fd_close(struct w2c_wasi__snapshot__preview1*, u32) { return 0; }
u32 w2c_wasi__snapshot__preview1_fd_seek(struct w2c_wasi__snapshot__preview1*, u32, u64, u32, u32) { return 70; }
void w2c_wasi__snapshot__preview1_proc_exit(struct w2c_wasi__snapshot__preview1*, u32 code)
{
    Log("exit(%u)\n", code);
    longjmp(s_exitJump, 1);
}

} /* extern "C" */

int main(int argc, char** argv)
{
    if (argc < 4) {
        fprintf(stderr, "headless <disc.cue> <frames> <out dir> [frame:buttons ...]\n");
        return 1;
    }
    std::string error;
    s_gameDisc = s_disc = DiscFromCue(argv[1], error);
    if (!s_disc) {
        fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    s_frames = atoi(argv[2]);
    s_out = argv[3];
    for (int i = 4; i < argc; i++) {
        int frame, buttons;
        if (!strncmp(argv[i], "ua=", 3)) {
            UaInit(s_gameDisc, argv[i] + 3);
        } else if (!strncmp(argv[i], "music=", 6)) {
            s_music = argv[i] + 6;
        } else if (sscanf(argv[i], "%d:%x", &frame, &buttons) == 2) {
            s_buttons[frame] = buttons;
        }
    }
    wasm_rt_init();
    int next = 0;
    for (;;) {
        const ModuleOps& m = s_modules[next];
        Log("--- %s (frame %d) ---\n", m.name, s_frame);
        s_module = &m;
        s_instance = calloc(1, m.size);
        m.instantiate(s_instance);
        s_mem = m.memory(s_instance)->data;
        volatile wasm_rt_trap_t trap = WASM_RT_TRAP_NONE;
        if (setjmp(s_exitJump) == 0) {
            trap = (wasm_rt_trap_t)wasm_rt_impl_try();
            if (trap == WASM_RT_TRAP_NONE) {
                m.initialize(s_instance);
                s_loaderAddr = m.loaderData(s_instance);
                if (!s_loaderData.empty()) {
                    memcpy(s_mem + s_loaderAddr, s_loaderData.data(), s_loaderData.size());
                    m.loaderRestored(s_instance);
                }
                m.bootMain(s_instance);
            }
        }
        if (trap != WASM_RT_TRAP_NONE) {
            Log("trap in %s: %s (frame %d)\n", m.name, wasm_rt_strerror(trap), s_frame);
            return 2;
        }
        m.free(s_instance);
        free(s_instance);
        int32_t n;
        memcpy(&n, s_loaderData.data(), 4);
        next = n >= 0 && n <= 2 ? n : 0;
    }
}
