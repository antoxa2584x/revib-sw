/*
 * The music picker: when the game asks for a music CD, the folders of the SD
 * card are shown over it, and the tracks chosen (a whole folder, or files one
 * by one, in the order chosen) become the audio CD put in the drive. Its
 * words are Ukrainian, as the game's are.
 */
#include <dirent.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <algorithm>
#include <switch.h>

#include "host.h"

namespace {

struct Entry {
    std::string name;
    bool dir;
};

bool s_open;
std::string s_dir;
std::vector<Entry> s_entries;
std::vector<std::string> s_chosen; /* paths, in the order chosen */
int s_cursor, s_top;
uint64_t s_repeatAt;

const int ROWS = 10;
const size_t MAX_TRACKS = 99;

uint64_t NowMs()
{
    return armTicksToNs(armGetSystemTick()) / 1000000;
}

bool IsMusic(const std::string& name)
{
    size_t dot = name.rfind('.');
    if (dot == std::string::npos) {
        return false;
    }
    std::string ext = name.substr(dot + 1);
    for (char& c : ext) {
        c = (char)tolower((unsigned char)c);
    }
    return ext == "mp3" || ext == "flac" || ext == "wav" || ext == "ogg";
}

bool IsRoot(const std::string& dir)
{
    return dir.size() <= 6; /* "sdmc:/" */
}

std::string Join(const std::string& dir, const std::string& name)
{
    return dir.back() == '/' ? dir + name : dir + "/" + name;
}

std::string Parent(const std::string& dir)
{
    size_t slash = dir.rfind('/');
    if (slash == std::string::npos || slash < 6) {
        return "sdmc:/";
    }
    return dir.substr(0, slash);
}

bool NameLess(const Entry& a, const Entry& b)
{
    if (a.dir != b.dir) {
        return a.dir;
    }
    return strcasecmp(a.name.c_str(), b.name.c_str()) < 0;
}

/* the folders and music files of `dir`, ".." first */
bool List(const std::string& dir, std::vector<Entry>& out)
{
    DIR* d = opendir(dir.c_str());
    if (d == nullptr) {
        return false;
    }
    out.clear();
    while (struct dirent* e = readdir(d)) {
        std::string name = e->d_name;
        if (name.empty() || name[0] == '.') {
            continue;
        }
        if (e->d_type == DT_DIR) {
            out.push_back({ name, true });
        } else if (IsMusic(name)) {
            out.push_back({ name, false });
        }
    }
    closedir(d);
    std::sort(out.begin(), out.end(), NameLess);
    if (!IsRoot(dir)) {
        out.insert(out.begin(), { "..", true });
    }
    return true;
}

void Enter(const std::string& dir, const std::string& from = "")
{
    std::vector<Entry> entries;
    if (!List(dir, entries)) {
        return;
    }
    s_dir = dir;
    s_entries.swap(entries);
    s_cursor = s_top = 0;
    /* back from a folder: on it */
    for (size_t i = 0; i < s_entries.size(); i++) {
        if (s_entries[i].dir && s_entries[i].name == from) {
            s_cursor = (int)i;
        }
    }
}

/* the music files of a folder, by name */
std::vector<std::string> FolderTracks(const std::string& dir)
{
    std::vector<Entry> entries;
    std::vector<std::string> out;
    if (List(dir, entries)) {
        for (const Entry& e : entries) {
            if (!e.dir && out.size() < MAX_TRACKS) {
                out.push_back(Join(dir, e.name));
            }
        }
    }
    return out;
}

void Move(int by)
{
    int n = (int)s_entries.size();
    if (n == 0) {
        return;
    }
    s_cursor = std::max(0, std::min(n - 1, s_cursor + by));
}

/* `text` cut to `width` pixels, with "…" */
std::string Fit(const std::string& text, int width, int size)
{
    if (VideoTextWidth(text.c_str(), size) <= width) {
        return text;
    }
    std::string s = text;
    while (!s.empty() && VideoTextWidth((s + "…").c_str(), size) > width) {
        /* a whole UTF-8 character off the end */
        while (!s.empty() && ((unsigned char)s.back() & 0xC0) == 0x80) {
            s.pop_back();
        }
        if (!s.empty()) {
            s.pop_back();
        }
    }
    return s + "…";
}

} /* namespace */

void PickerOpen(const std::string& dir)
{
    s_chosen.clear();
    s_open = true;
    s_repeatAt = 0;
    Enter(dir);
    if (s_entries.empty() && dir != "sdmc:/") {
        DIR* d = opendir(dir.c_str());
        if (d == nullptr) {
            Enter("sdmc:/");
        } else {
            closedir(d);
        }
    }
}

bool PickerIsOpen()
{
    return s_open;
}

std::string PickerDir()
{
    return s_dir;
}

int PickerInput(uint64_t held, uint64_t down, std::vector<std::string>& files)
{
    if (!s_open) {
        return PICKER_NONE;
    }
    /* up and down, again and again while held */
    const uint64_t up = HidNpadButton_Up | HidNpadButton_StickLUp;
    const uint64_t dn = HidNpadButton_Down | HidNpadButton_StickLDown;
    uint64_t now = NowMs();
    if (down & (up | dn)) {
        Move(down & up ? -1 : 1);
        s_repeatAt = now + 400;
    } else if ((held & (up | dn)) && now >= s_repeatAt) {
        Move(held & up ? -1 : 1);
        s_repeatAt = now + 70;
    }
    if (down & (HidNpadButton_L | HidNpadButton_Left | HidNpadButton_StickLLeft)) {
        Move(-ROWS);
    }
    if (down & (HidNpadButton_R | HidNpadButton_Right | HidNpadButton_StickLRight)) {
        Move(ROWS);
    }

    const Entry* entry = s_cursor < (int)s_entries.size() ? &s_entries[s_cursor] : nullptr;
    if (down & HidNpadButton_A && entry) {
        if (entry->name == "..") {
            std::string from = s_dir.substr(s_dir.rfind('/') + 1);
            Enter(Parent(s_dir), from);
        } else if (entry->dir) {
            Enter(Join(s_dir, entry->name));
        } else {
            std::string path = Join(s_dir, entry->name);
            auto it = std::find(s_chosen.begin(), s_chosen.end(), path);
            if (it != s_chosen.end()) {
                s_chosen.erase(it);
            } else if (s_chosen.size() < MAX_TRACKS) {
                s_chosen.push_back(path);
            }
            Move(1);
        }
    } else if (down & HidNpadButton_Y) {
        /* a whole folder: the one under the cursor, or this one */
        std::string dir = entry && entry->dir && entry->name != ".." ? Join(s_dir, entry->name) : s_dir;
        files = FolderTracks(dir);
        if (!files.empty()) {
            s_open = false;
            return PICKER_INSERT;
        }
    } else if (down & HidNpadButton_X) {
        s_chosen.clear();
    } else if (down & HidNpadButton_Plus) {
        files = s_chosen.empty() ? FolderTracks(s_dir) : s_chosen;
        if (!files.empty()) {
            s_open = false;
            return PICKER_INSERT;
        }
    } else if (down & HidNpadButton_B) {
        if (IsRoot(s_dir)) {
            s_open = false;
            return PICKER_CANCEL;
        }
        std::string from = s_dir.substr(s_dir.rfind('/') + 1);
        Enter(Parent(s_dir), from);
    } else if (down & HidNpadButton_Minus) {
        s_open = false;
        return PICKER_CANCEL;
    }
    return PICKER_NONE;
}

void PickerDraw()
{
    if (!s_open) {
        return;
    }
    VideoRect(0, 0, 1280, 720, 0, 215);
    VideoText(80, 40, "Оберіть музику", 0xFFFFFF, 44);
    VideoText(80, 96, Fit(s_dir, 1120, 26).c_str(), 0x909090, 26);

    if (s_cursor < s_top) {
        s_top = s_cursor;
    }
    if (s_cursor >= s_top + ROWS) {
        s_top = s_cursor - ROWS + 1;
    }
    if (s_entries.empty()) {
        VideoText(110, 160, "Тут немає ні тек, ні музики (MP3, FLAC, OGG, WAV).", 0xA0A0A0, 30);
    }
    for (int i = s_top; i < (int)s_entries.size() && i < s_top + ROWS; i++) {
        const Entry& e = s_entries[i];
        int y = 146 + (i - s_top) * 44;
        if (i == s_cursor) {
            VideoRect(70, y - 4, 1140, 42, 0xFFFFFF, 40);
        }
        uint32_t color = i == s_cursor ? 0xFFFFFF : 0xB0B0B0;
        if (e.dir) {
            std::string name = e.name == ".." ? "← .." : e.name + "/";
            VideoText(110, y, Fit(name, 1040, 30).c_str(), color, 30);
        } else {
            auto it = std::find(s_chosen.begin(), s_chosen.end(), Join(s_dir, e.name));
            /* a box, filled with the track's number once chosen */
            VideoRect(84, y + 6, 20, 20, 0xFFFFFF, it != s_chosen.end() ? 220 : 60);
            if (it != s_chosen.end()) {
                std::string n = std::to_string(it - s_chosen.begin() + 1);
                VideoText(1140 - VideoTextWidth(n.c_str(), 26), y + 2, n.c_str(), 0xFFFFFF, 26);
            }
            VideoText(120, y, Fit(e.name, 1000, 30).c_str(), color, 30);
        }
    }
    if ((int)s_entries.size() > ROWS) {
        /* where in the list */
        int bar = std::max(20, 440 * ROWS / (int)s_entries.size());
        int at = (440 - bar) * s_top / std::max(1, (int)s_entries.size() - ROWS);
        VideoRect(1222, 146 + at, 6, bar, 0xFFFFFF, 90);
    }

    std::string count = s_chosen.empty() ? "уся тека" : "обрано: " + std::to_string(s_chosen.size());
    VideoText(80, 616, "A — відкрити / обрати трек     Y — уся тека     X — зняти вибір", 0x909090, 24);
    VideoText(80, 652, ("+ — вставити диск (" + count + ")     B — назад     − — скасувати").c_str(), 0x909090, 24);
}
