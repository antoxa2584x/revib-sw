/*
 * The discs: the game's, from a .cue sheet and its .bin files on the SD card,
 * and audio CDs made of folders of music (port/web/vib.js does the same in
 * the browser).
 */
#include <dirent.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <algorithm>
#include <map>

#include "host.h"

#include "third_party/dr_wav.h"
#include "third_party/dr_flac.h"
#include "third_party/dr_mp3.h"
#define STB_VORBIS_HEADER_ONLY
#include "third_party/stb_vorbis.c"

static std::string Lower(std::string s)
{
    for (char& c : s) {
        c = (char)tolower((unsigned char)c);
    }
    return s;
}

static std::string Extension(const std::string& name)
{
    size_t dot = name.rfind('.');
    return dot == std::string::npos ? "" : Lower(name.substr(dot + 1));
}

static bool IsMusic(const std::string& name)
{
    std::string ext = Extension(name);
    return ext == "mp3" || ext == "flac" || ext == "wav" || ext == "ogg";
}

/* --- discs --- */

Disc::~Disc()
{
    for (FILE* f : files) {
        fclose(f);
    }
    for (PcmTrack* t : pcm) {
        delete t;
    }
}

std::vector<int> Disc::toc() const
{
    std::vector<int> starts;
    for (const Track& t : tracks) {
        if (!t.gap) {
            starts.push_back(t.start);
        }
    }
    starts.push_back(leadOut);
    return starts;
}

int Disc::raw(int lba, uint8_t* dest)
{
    if (lba < 0 || lba >= leadOut) {
        return 0;
    }
    const Track* t = &tracks[0];
    for (int i = (int)tracks.size() - 1; i >= 0; i--) {
        if (lba >= tracks[i].firstSector) {
            t = &tracks[i];
            break;
        }
    }
    if (t->pcm != nullptr) {
        memset(dest, 0, SECTOR);
        PcmTrack* pcm = t->pcm;
        if (pcm->silence || !pcm->load()) {
            return 1;
        }
        size_t from = (size_t)(lba - t->firstSector) * SECTOR_SAMPLES * 2;
        if (from < pcm->samples.size()) {
            size_t n = std::min((size_t)SECTOR_SAMPLES * 2, pcm->samples.size() - from);
            memcpy(dest, &pcm->samples[from], n * 2);
        }
        return 1;
    }
    FILE* f = files[t->file];
    if (fseek(f, t->offset + (long)(lba - t->firstSector) * t->sectorSize, SEEK_SET) != 0
        || fread(dest, 1, t->sectorSize, f) != (size_t)t->sectorSize) {
        memset(dest, 0, SECTOR);
    }
    return 1;
}

bool Disc::data(int lba, uint8_t* dest)
{
    const Track& t = tracks[0];
    if (UaRead(lba, dest)) {
        return true;
    }
    if (t.audio || t.file < 0 || lba < 0) {
        return false;
    }
    uint8_t sector[SECTOR];
    FILE* f = files[t.file];
    if (fseek(f, t.offset + (long)(lba - t.firstSector) * t.sectorSize, SEEK_SET) != 0
        || fread(sector, 1, t.sectorSize, f) != (size_t)t.sectorSize) {
        return false;
    }
    memcpy(dest, sector + t.dataOffset, 2048);
    UaPatchSector(lba, dest);
    return true;
}

/* --- .cue sheets --- */

static int MsfToFrames(const char* text)
{
    int m = 0, s = 0, f = 0;
    sscanf(text, "%d:%d:%d", &m, &s, &f);
    return (m * 60 + s) * 75 + f;
}

static int SectorSizeOf(const std::string& mode)
{
    if (mode == "AUDIO") {
        return SECTOR;
    }
    size_t slash = mode.find('/');
    return slash == std::string::npos ? SECTOR : atoi(mode.c_str() + slash + 1);
}

struct CueFile {
    std::string name;
    struct CueTrack {
        int number;
        std::string mode;
        int index0 = -1, index1 = -1;
    };
    std::vector<CueTrack> tracks;
};

Disc* DiscFromCue(const std::string& path, std::string& error)
{
    FILE* cue = fopen(path.c_str(), "rb");
    if (cue == nullptr) {
        error = "Cannot open " + path;
        return nullptr;
    }
    std::vector<CueFile> sheet;
    char line[1024];
    while (fgets(line, sizeof(line), cue)) {
        char* p = line;
        while (*p == ' ' || *p == '\t') {
            p++;
        }
        p[strcspn(p, "\r\n")] = 0;
        if (strncasecmp(p, "FILE", 4) == 0) {
            CueFile file;
            char* q = p + 4;
            while (*q == ' ') {
                q++;
            }
            if (*q == '"') {
                char* end = strchr(q + 1, '"');
                file.name.assign(q + 1, end ? end - q - 1 : strlen(q + 1));
            } else {
                char* end = strchr(q, ' ');
                file.name.assign(q, end ? end - q : strlen(q));
            }
            sheet.push_back(file);
        } else if (strncasecmp(p, "TRACK", 5) == 0 && !sheet.empty()) {
            CueFile::CueTrack track;
            char mode[64] = "";
            track.number = 0;
            sscanf(p + 5, "%d %63s", &track.number, mode);
            track.mode = mode;
            for (char& c : track.mode) {
                c = (char)toupper((unsigned char)c);
            }
            sheet.back().tracks.push_back(track);
        } else if (strncasecmp(p, "INDEX", 5) == 0 && !sheet.empty() && !sheet.back().tracks.empty()) {
            int index = -1;
            char msf[32] = "";
            sscanf(p + 5, "%d %31s", &index, msf);
            if (index == 0) {
                sheet.back().tracks.back().index0 = MsfToFrames(msf);
            } else if (index == 1) {
                sheet.back().tracks.back().index1 = MsfToFrames(msf);
            }
        }
    }
    fclose(cue);

    std::string dir = path.substr(0, path.rfind('/') + 1);
    Disc* disc = new Disc();
    disc->label = path.substr(path.rfind('/') + 1);
    disc->label = disc->label.substr(0, disc->label.size() - 4);
    int base = 0; /* the sector of the start of the file */
    for (const CueFile& file : sheet) {
        /* (the sheet may name the file with a path of the machine that made it) */
        std::string name = file.name;
        size_t sep = name.find_last_of("/\\");
        if (sep != std::string::npos) {
            name = name.substr(sep + 1);
        }
        FILE* f = fopen((dir + name).c_str(), "rb");
        if (f == nullptr) {
            error = "The disc image needs \"" + name + "\" next to its .cue.";
            delete disc;
            return nullptr;
        }
        setvbuf(f, nullptr, _IOFBF, 32 * 1024);
        disc->files.push_back(f);
        int fileIndex = (int)disc->files.size() - 1;
        for (const CueFile::CueTrack& ct : file.tracks) {
            Track t;
            t.number = ct.number;
            t.audio = ct.mode == "AUDIO";
            t.sectorSize = SectorSizeOf(ct.mode);
            int index1 = ct.index1 >= 0 ? ct.index1 : ct.index0 >= 0 ? ct.index0 : 0;
            int index0 = ct.index0 >= 0 ? ct.index0 : index1;
            t.firstSector = base + index0;
            t.start = base + index1;
            t.file = fileIndex;
            t.offset = (long)index0 * t.sectorSize;
            t.dataOffset = ct.mode.rfind("MODE2", 0) == 0 ? 24 : ct.mode.rfind("MODE1/2352", 0) == 0 ? 16 : 0;
            disc->tracks.push_back(t);
        }
        struct stat st;
        stat((dir + name).c_str(), &st);
        base += (int)(st.st_size / (file.tracks.empty() ? SECTOR : SectorSizeOf(file.tracks[0].mode)));
    }
    disc->leadOut = base;
    uint8_t sector[2048];
    if (disc->tracks.empty() || !disc->data(16, sector)) {
        error = "This disc image has no data track.";
        delete disc;
        return nullptr;
    }
    return disc;
}

std::string FindCue(const std::string& dir)
{
    DIR* d = opendir(dir.c_str());
    if (d == nullptr) {
        return "";
    }
    std::string found;
    while (struct dirent* e = readdir(d)) {
        if (Extension(e->d_name) == "cue") {
            found = dir + "/" + e->d_name;
            break;
        }
    }
    closedir(d);
    return found;
}

/* --- music --- */

/* a file's frames and rate, as its decoder gives them */
static bool MeasureFile(const std::string& path, uint64_t& frames, uint32_t& rate)
{
    std::string ext = Extension(path);
    if (ext == "wav") {
        drwav wav;
        if (!drwav_init_file(&wav, path.c_str(), nullptr)) {
            return false;
        }
        frames = wav.totalPCMFrameCount;
        rate = wav.sampleRate;
        drwav_uninit(&wav);
    } else if (ext == "flac") {
        drflac* flac = drflac_open_file(path.c_str(), nullptr);
        if (flac == nullptr) {
            return false;
        }
        frames = flac->totalPCMFrameCount;
        rate = flac->sampleRate;
        drflac_close(flac);
    } else if (ext == "mp3") {
        drmp3 mp3;
        if (!drmp3_init_file(&mp3, path.c_str(), nullptr)) {
            return false;
        }
        rate = mp3.sampleRate;
        frames = drmp3_get_pcm_frame_count(&mp3);
        drmp3_uninit(&mp3);
    } else if (ext == "ogg") {
        int err = 0;
        stb_vorbis* ogg = stb_vorbis_open_filename(path.c_str(), &err, nullptr);
        if (ogg == nullptr) {
            return false;
        }
        frames = stb_vorbis_stream_length_in_samples(ogg);
        rate = stb_vorbis_get_info(ogg).sample_rate;
        stb_vorbis_close(ogg);
    } else {
        return false;
    }
    return frames > 0 && rate > 0;
}

/* the files measured already, with their sizes when they were */
struct Measured {
    long size;
    uint64_t frames;
    uint32_t rate;
};
static std::map<std::string, Measured> s_measured;

static bool Measure(const std::string& path, uint64_t& frames, uint32_t& rate)
{
    struct stat st;
    long size = stat(path.c_str(), &st) == 0 ? (long)st.st_size : -1;
    auto it = s_measured.find(path);
    if (it != s_measured.end() && it->second.size == size) {
        frames = it->second.frames;
        rate = it->second.rate;
        return true;
    }
    if (!MeasureFile(path, frames, rate)) {
        return false;
    }
    s_measured[path] = Measured { size, frames, rate };
    return true;
}

/* a file decoded: interleaved 16-bit samples */
static int16_t* Decode(const std::string& path, uint64_t& frames, uint32_t& rate, uint32_t& channels)
{
    std::string ext = Extension(path);
    if (ext == "wav") {
        unsigned int c, r;
        drwav_uint64 n;
        int16_t* s = drwav_open_file_and_read_pcm_frames_s16(path.c_str(), &c, &r, &n, nullptr);
        frames = n, rate = r, channels = c;
        return s;
    }
    if (ext == "flac") {
        unsigned int c, r;
        drflac_uint64 n;
        int16_t* s = drflac_open_file_and_read_pcm_frames_s16(path.c_str(), &c, &r, &n, nullptr);
        frames = n, rate = r, channels = c;
        return s;
    }
    if (ext == "mp3") {
        drmp3_config config;
        drmp3_uint64 n;
        int16_t* s = drmp3_open_file_and_read_pcm_frames_s16(path.c_str(), &config, &n, nullptr);
        frames = n, rate = config.sampleRate, channels = config.channels;
        return s;
    }
    if (ext == "ogg") {
        int c, r;
        short* s = nullptr;
        int n = stb_vorbis_decode_filename(path.c_str(), &c, &r, &s);
        if (n <= 0) {
            return nullptr;
        }
        /* (stb_vorbis allocates with malloc() as the others do) */
        frames = n, rate = r, channels = c;
        return s;
    }
    return nullptr;
}

/* the tracks decoded, the most recent last: only a few are kept */
static std::vector<PcmTrack*> s_decoded;

bool PcmTrack::load()
{
    if (!samples.empty()) {
        return true;
    }
    uint64_t n = 0;
    uint32_t rate = 0, channels = 0;
    Log("music: decoding %s\n", path.c_str());
    int16_t* in = Decode(path, n, rate, channels);
    samples.assign((size_t)frames * 2, 0);
    if (in != nullptr && rate > 0 && channels > 0) {
        /* to stereo, at 44100 Hz (linear between the source's samples) */
        uint64_t step = ((uint64_t)rate << 16) / 44100;
        uint64_t at = 0;
        for (uint32_t i = 0; i < frames; i++, at += step) {
            uint64_t index = at >> 16;
            if (index >= n) {
                break;
            }
            uint64_t next = index + 1 < n ? index + 1 : index;
            int frac = (int)(at & 0xFFFF);
            for (int c = 0; c < 2; c++) {
                uint32_t ch = c < (int)channels ? c : 0;
                int a = in[index * channels + ch], b = in[next * channels + ch];
                samples[i * 2 + c] = (int16_t)(a + (((b - a) * frac) >> 16));
            }
        }
        free(in);
    } else {
        Log("music: cannot decode %s\n", path.c_str());
    }
    s_decoded.push_back(this);
    while (s_decoded.size() > 3) {
        std::vector<int16_t>().swap(s_decoded.front()->samples);
        s_decoded.erase(s_decoded.begin());
    }
    return true;
}

static bool NameLess(const std::string& a, const std::string& b)
{
    return strcasecmp(a.c_str(), b.c_str()) < 0;
}

std::vector<Album> ScanMusicIn(const std::string& root)
{
    std::vector<Album> albums;
    DIR* d = opendir(root.c_str());
    if (d == nullptr) {
        return albums;
    }
    Album loose;
    loose.name = "music";
    loose.dir = root;
    std::vector<std::string> dirs;
    while (struct dirent* e = readdir(d)) {
        std::string name = e->d_name;
        if (name == "." || name == "..") {
            continue;
        }
        if (e->d_type == DT_DIR) {
            dirs.push_back(name);
        } else if (IsMusic(name)) {
            loose.files.push_back(name);
        }
    }
    closedir(d);
    std::sort(dirs.begin(), dirs.end(), NameLess);
    for (const std::string& name : dirs) {
        Album album;
        album.name = name;
        album.dir = root + "/" + name;
        if (DIR* a = opendir(album.dir.c_str())) {
            while (struct dirent* e = readdir(a)) {
                if (e->d_type != DT_DIR && IsMusic(e->d_name)) {
                    album.files.push_back(e->d_name);
                }
            }
            closedir(a);
        }
        if (!album.files.empty()) {
            std::sort(album.files.begin(), album.files.end(), NameLess);
            albums.push_back(album);
        }
    }
    if (!loose.files.empty()) {
        std::sort(loose.files.begin(), loose.files.end(), NameLess);
        albums.push_back(loose);
    }
    return albums;
}

Disc* AudioDisc(const Album& album, void (*progress)(int done, int of))
{
    const int GAP = 150;
    Disc* disc = new Disc();
    disc->label = album.name;
    disc->music = true;
    PcmTrack* silence = new PcmTrack();
    silence->silence = true;
    silence->frames = GAP * SECTOR_SAMPLES;
    silence->sectors = GAP;
    disc->pcm.push_back(silence);
    int lba = 0;
    int count = std::min((int)album.files.size(), 99);
    for (int i = 0; i < count; i++) {
        if (progress) {
            progress(i, count);
        }
        std::string path = album.dir.empty() ? album.files[i] : album.dir + "/" + album.files[i];
        uint64_t frames;
        uint32_t rate;
        if (!Measure(path, frames, rate)) {
            Log("music: cannot read %s\n", path.c_str());
            continue;
        }
        PcmTrack* t = new PcmTrack();
        t->path = path;
        t->name = album.files[i];
        t->frames = (uint32_t)(frames * 44100 / rate);
        t->sectors = (t->frames + SECTOR_SAMPLES - 1) / SECTOR_SAMPLES;
        disc->pcm.push_back(t);
        if (lba > 0) {
            Track gap;
            gap.gap = gap.audio = true;
            gap.firstSector = gap.start = lba;
            gap.pcm = silence;
            disc->tracks.push_back(gap);
            lba += GAP;
        }
        Track track;
        track.number = (int)disc->pcm.size() - 1;
        track.audio = true;
        track.firstSector = track.start = lba;
        track.pcm = t;
        disc->tracks.push_back(track);
        lba += t->sectors;
    }
    disc->leadOut = lba;
    if (disc->tracks.empty()) {
        delete disc;
        return nullptr;
    }
    return disc;
}

std::vector<Album> ScanMusic()
{
    return ScanMusicIn(VIB_DIR "/music");
}
