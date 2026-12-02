/*
 * The Ukrainian translation, and the English version's words for its own CD
 * made the SD card's (port/nx/tools/translate.py made the patch, ua.bin):
 * the English version's models redrawn with Ukrainian words as new files
 * beside them, the language menu's sixth name, made from the player's own
 * disc as it is read. The files the patch changes (archives, and the
 * executables for the archive linked into them) are rebuilt in memory, and
 * the disc's directory is changed as it is read to send the game to them,
 * past the end of the disc.
 */
#include <string.h>
#include <strings.h>
#include <algorithm>
#include <map>

#include "host.h"

namespace {

/* the files rebuilt start at this sector (past any CD) */
const int VIRTUAL_LBA = 300000;

/* the archive linked into each executable: its address (boot.cpp's port_builtin_archive) */
struct Builtin {
    const char* name;
    uint32_t address;
};
const Builtin BUILTINS[] = { { "MAIN_T.EXE", 0x8001A2BC }, { "MAIN_G.EXE", 0x8001E408 }, { "MAIN_K.EXE", 0x8001A0C8 } };

uint32_t Le32(const uint8_t* p)
{
    return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

uint16_t Le16(const uint8_t* p)
{
    return p[0] | p[1] << 8;
}

void Put32(std::vector<uint8_t>& out, uint32_t v)
{
    for (int i = 0; i < 4; i++) {
        out.push_back((v >> (i * 8)) & 0xFF);
    }
}

void Put16(std::vector<uint8_t>& out, uint16_t v)
{
    out.push_back(v & 0xFF);
    out.push_back(v >> 8);
}

/* --- the patch --- */

struct ObjectPatch {
    int index; /* -1: a new object */
    std::vector<uint16_t> removed;
    std::vector<int16_t> vertices; /* x, y, z */
    std::vector<uint16_t> lines;   /* v0, v1 */
    uint8_t color[4];
    uint8_t flag;
};

/* an operation on a movie (ModelMovie.h's .anm files) */
struct MovieOp {
    char op;     /* 'M' move, 'C' copy, 'F' a frame added, 'U' a scale taken off */
    int object, copy, frame;
    int16_t x, y;
};

struct FilePatch {
    std::string container, source, target;
    char kind; /* 'T' a model, 'A' a movie */
    std::vector<ObjectPatch> objects;
    std::vector<MovieOp> ops;
};
struct Reader {
    const uint8_t* p;
    const uint8_t* end;
    bool ok = true;
    bool Need(size_t n)
    {
        if ((size_t)(end - p) < n) {
            ok = false;
        }
        return ok;
    }
    uint32_t U32()
    {
        if (!Need(4)) return 0;
        uint32_t v = Le32(p);
        p += 4;
        return v;
    }
    uint16_t U16()
    {
        if (!Need(2)) return 0;
        uint16_t v = Le16(p);
        p += 2;
        return v;
    }
    uint8_t U8()
    {
        if (!Need(1)) return 0;
        return *p++;
    }
    std::string Str()
    {
        int n = U8();
        if (!Need(n)) return "";
        std::string s((const char*)p, n);
        p += n;
        return s;
    }
};

bool ParsePatch(const std::vector<uint8_t>& data, std::vector<FilePatch>& files)
{
    if (data.size() < 8 || memcmp(data.data(), "UAP2", 4) != 0) {
        return false;
    }
    Reader r { data.data() + 4, data.data() + data.size() };
    uint32_t count = r.U32();
    for (uint32_t f = 0; f < count && r.ok; f++) {
        FilePatch file;
        file.container = r.Str();
        file.source = r.Str();
        file.target = r.Str();
        file.kind = (char)r.U8();
        uint32_t n = r.U32();
        if (file.kind == 'A') {
            for (uint32_t i = 0; i < n && r.ok; i++) {
                MovieOp op = {};
                op.op = (char)r.U8();
                switch (op.op) {
                case 'M':
                    op.object = r.U8();
                    op.x = (int16_t)r.U16();
                    op.y = (int16_t)r.U16();
                    break;
                case 'C':
                    op.object = r.U8();
                    op.copy = r.U8();
                    op.x = (int16_t)r.U16();
                    op.y = (int16_t)r.U16();
                    break;
                case 'F':
                    op.frame = r.U16();
                    break;
                case 'U':
                    op.frame = r.U16();
                    op.object = r.U8();
                    break;
                default:
                    return false;
                }
                file.ops.push_back(op);
            }
        } else {
            for (uint32_t o = 0; o < n && r.ok; o++) {
                ObjectPatch op;
                uint16_t index = r.U16();
                op.index = index == 0xFFFF ? -1 : index;
                for (int k = r.U16(); k > 0 && r.ok; k--) {
                    op.removed.push_back(r.U16());
                }
                for (int k = r.U16(); k > 0 && r.ok; k--) {
                    for (int c = 0; c < 3; c++) {
                        op.vertices.push_back((int16_t)r.U16());
                    }
                }
                for (int k = r.U16(); k > 0 && r.ok; k--) {
                    op.lines.push_back(r.U16());
                    op.lines.push_back(r.U16());
                }
                for (int c = 0; c < 4; c++) {
                    op.color[c] = r.U8();
                }
                op.flag = r.U8();
                file.objects.push_back(op);
            }
        }
        files.push_back(file);
    }
    return r.ok;
}

/* --- movies (src/game/unk_25590.cpp): frames of objects moved --- */

struct MovieEntry {
    int object, flags;
    std::vector<int16_t> values; /* rotation, scale, translation, as the flags say */
};

bool PatchMovie(std::vector<uint8_t>& data, const FilePatch& patch)
{
    size_t n = data.size() / 2;
    std::vector<int16_t> s(n);
    memcpy(s.data(), data.data(), n * 2);
    if (n < 2) {
        return false;
    }
    bool header = s[0] == -0x8000;
    int rate = header ? s[1] : 60;
    size_t first = header ? 3 : 1;
    int count = header ? s[2] : s[0];
    if (first + count + 1 > n) {
        return false;
    }
    std::vector<std::vector<MovieEntry>> frames(count);
    for (int f = 0; f < count; f++) {
        size_t at = (uint16_t)s[first + f], end = (uint16_t)s[first + f + 1];
        if (end > n || at > end) {
            return false;
        }
        while (at < end) {
            MovieEntry e;
            uint16_t w = (uint16_t)s[at++];
            e.object = w & 0xFF;
            e.flags = w >> 8;
            int values = 3 * (((e.flags & 1) != 0) + ((e.flags & 2) != 0) + ((e.flags & 4) != 0));
            if (at + values > end) {
                return false;
            }
            e.values.assign(s.begin() + at, s.begin() + at + values);
            at += values;
            frames[f].push_back(e);
        }
    }
    /* where the translation is, in an entry's values */
    auto move = [](MovieEntry& e) -> int16_t* {
        if (!(e.flags & 4)) {
            return nullptr;
        }
        return &e.values[3 * (((e.flags & 1) != 0) + ((e.flags & 2) != 0))];
    };
    for (const MovieOp& op : patch.ops) {
        switch (op.op) {
        case 'M':
            for (auto& frame : frames) {
                for (MovieEntry& e : frame) {
                    if (e.object == op.object && move(e)) {
                        move(e)[0] = op.x;
                        move(e)[1] = op.y;
                    }
                }
            }
            break;
        case 'C':
            for (auto& frame : frames) {
                std::vector<MovieEntry> copies;
                for (MovieEntry& e : frame) {
                    if (e.object == op.object) {
                        MovieEntry c = e;
                        c.object = op.copy;
                        if (move(c)) {
                            move(c)[0] = op.x;
                            move(c)[1] = op.y;
                        }
                        copies.push_back(c);
                    }
                }
                frame.insert(frame.end(), copies.begin(), copies.end());
            }
            break;
        case 'F':
            if (op.frame >= (int)frames.size()) {
                return false;
            }
            frames.push_back(frames[op.frame]);
            break;
        case 'U':
            if (op.frame >= (int)frames.size()) {
                return false;
            }
            for (MovieEntry& e : frames[op.frame]) {
                if (e.object == op.object && (e.flags & 2)) {
                    size_t at = 3 * ((e.flags & 1) != 0);
                    e.values.erase(e.values.begin() + at, e.values.begin() + at + 3);
                    e.flags &= ~2;
                }
            }
            break;
        }
    }
    /* written again: the header, the frames' offsets (in shorts, from the start), the frames */
    std::vector<int16_t> out;
    if (header) {
        out = { (int16_t)-0x8000, (int16_t)rate, (int16_t)frames.size() };
    } else {
        out = { (int16_t)frames.size() };
    }
    size_t table = out.size();
    out.resize(table + frames.size() + 1);
    for (size_t f = 0; f < frames.size(); f++) {
        out[table + f] = (int16_t)out.size();
        for (const MovieEntry& e : frames[f]) {
            out.push_back((int16_t)(e.object | e.flags << 8));
            out.insert(out.end(), e.values.begin(), e.values.end());
        }
    }
    out[table + frames.size()] = (int16_t)out.size();
    data.resize(out.size() * 2);
    memcpy(data.data(), out.data(), data.size());
    return true;
}
/* --- TMD models (src/game/TmdLineObj.cpp) --- */

struct TmdObject {
    std::vector<uint8_t> vertices; /* 8 bytes each */
    std::vector<uint8_t> normals;
    std::vector<std::vector<uint8_t>> prims; /* each with its 4-byte header */
    int32_t scale;
};

bool ParseTmd(const std::vector<uint8_t>& data, uint32_t& id, uint32_t& flags, std::vector<TmdObject>& objects)
{
    if (data.size() < 12) {
        return false;
    }
    id = Le32(&data[0]);
    flags = Le32(&data[4]);
    uint32_t count = Le32(&data[8]);
    const size_t base = 12;
    if (base + count * 28 > data.size()) {
        return false;
    }
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t* t = &data[base + i * 28];
        uint32_t vtop = Le32(t), nv = Le32(t + 4), ntop = Le32(t + 8), nn = Le32(t + 12);
        uint32_t ptop = Le32(t + 16), np = Le32(t + 20);
        TmdObject o;
        o.scale = (int32_t)Le32(t + 24);
        if (base + vtop + nv * 8 > data.size() || base + ntop + nn * 8 > data.size()) {
            return false;
        }
        o.vertices.assign(&data[base + vtop], &data[base + vtop] + nv * 8);
        o.normals.assign(&data[base + ntop], &data[base + ntop] + nn * 8);
        size_t at = base + ptop;
        for (uint32_t k = 0; k < np; k++) {
            if (at + 4 > data.size()) {
                return false;
            }
            size_t size = 4 + data[at + 1] * 4;
            if (at + size > data.size()) {
                return false;
            }
            o.prims.emplace_back(&data[at], &data[at] + size);
            at += size;
        }
        objects.push_back(o);
    }
    return true;
}

std::vector<uint8_t> BuildTmd(uint32_t id, uint32_t flags, const std::vector<TmdObject>& objects)
{
    std::vector<uint8_t> table, blobs;
    uint32_t start = objects.size() * 28;
    for (const TmdObject& o : objects) {
        uint32_t vtop = start + blobs.size();
        blobs.insert(blobs.end(), o.vertices.begin(), o.vertices.end());
        uint32_t ntop = start + blobs.size();
        blobs.insert(blobs.end(), o.normals.begin(), o.normals.end());
        uint32_t ptop = start + blobs.size();
        for (const auto& p : o.prims) {
            blobs.insert(blobs.end(), p.begin(), p.end());
        }
        Put32(table, vtop);
        Put32(table, o.vertices.size() / 8);
        Put32(table, ntop);
        Put32(table, o.normals.size() / 8);
        Put32(table, ptop);
        Put32(table, o.prims.size());
        Put32(table, (uint32_t)o.scale);
    }
    std::vector<uint8_t> out;
    Put32(out, id);
    Put32(out, flags);
    Put32(out, objects.size());
    out.insert(out.end(), table.begin(), table.end());
    out.insert(out.end(), blobs.begin(), blobs.end());
    return out;
}

void ApplyObject(TmdObject& o, const ObjectPatch& op)
{
    std::vector<std::vector<uint8_t>> kept;
    for (size_t i = 0; i < o.prims.size(); i++) {
        bool gone = false;
        for (uint16_t r : op.removed) {
            gone |= r == i;
        }
        if (!gone) {
            kept.push_back(o.prims[i]);
        }
    }
    o.prims.swap(kept);
    for (size_t i = 0; i < op.vertices.size(); i += 3) {
        for (int k = 0; k < 3; k++) {
            Put16(o.vertices, (uint16_t)op.vertices[i + k]);
        }
        Put16(o.vertices, 0);
    }
    for (size_t i = 0; i < op.lines.size(); i += 2) {
        /* a flat line: olen 3, ilen 2, the flag, mode 0x40; its colour, its two vertices */
        std::vector<uint8_t> p = { 3, 2, op.flag, 0x40, op.color[0], op.color[1], op.color[2], op.color[3] };
        Put16(p, op.lines[i]);
        Put16(p, op.lines[i + 1]);
        o.prims.push_back(p);
    }
}

bool PatchTmd(std::vector<uint8_t>& data, const FilePatch& patch)
{
    uint32_t id, flags;
    std::vector<TmdObject> objects;
    if (!ParseTmd(data, id, flags, objects)) {
        return false;
    }
    for (const ObjectPatch& op : patch.objects) {
        if (op.index < 0) {
            TmdObject o;
            o.scale = 0;
            ApplyObject(o, op);
            objects.push_back(o);
        } else if ((size_t)op.index < objects.size()) {
            ApplyObject(objects[op.index], op);
        } else {
            return false;
        }
    }
    data = BuildTmd(id, flags, objects);
    return true;
}

/* --- archives (PackedFiles.h) --- */

struct ArchiveEntry {
    std::string name;
    std::vector<uint8_t> data;
};

bool ParseArchive(const uint8_t* data, size_t size, std::vector<ArchiveEntry>& entries)
{
    if (size < 4) {
        return false;
    }
    uint32_t count = Le32(data);
    if (count > 4096 || 4 + count * 4 > size) {
        return false;
    }
    for (uint32_t i = 0; i < count; i++) {
        uint32_t off = Le32(data + 4 + i * 4);
        if (off >= size) {
            return false;
        }
        const uint8_t* end = (const uint8_t*)memchr(data + off, 0, size - off);
        if (end == nullptr) {
            return false;
        }
        size_t len = end - (data + off);
        size_t at = off + (len / 4 + 1) * 4;
        if (at + 4 > size) {
            return false;
        }
        uint32_t n = Le32(data + at);
        if (at + 4 + n > size) {
            return false;
        }
        entries.push_back({ std::string((const char*)data + off, len), std::vector<uint8_t>(data + at + 4, data + at + 4 + n) });
    }
    return true;
}

std::vector<uint8_t> BuildArchive(const std::vector<ArchiveEntry>& entries)
{
    std::vector<uint8_t> body;
    uint32_t start = 4 + entries.size() * 4;
    std::vector<uint8_t> out;
    Put32(out, entries.size());
    for (const ArchiveEntry& e : entries) {
        Put32(out, start + body.size());
        size_t name = (e.name.size() / 4 + 1) * 4;
        body.insert(body.end(), e.name.begin(), e.name.end());
        body.resize(body.size() + name - e.name.size(), 0);
        Put32(body, e.data.size());
        body.insert(body.end(), e.data.begin(), e.data.end());
        body.resize((body.size() + 3) & ~3, 0);
    }
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

/* --- the disc's files --- */

struct IsoFile {
    int lba;
    uint32_t size;
    int recordLba;    /* the directory sector of its record */
    int recordOffset; /* and where in it */
};

void Walk(Disc* disc, int lba, uint32_t size, const std::string& prefix, std::map<std::string, IsoFile>& files, int depth)
{
    if (depth > 8) {
        return;
    }
    uint8_t sector[2048];
    for (uint32_t done = 0; done < size; done += 2048) {
        int at = lba + done / 2048;
        if (!disc->data(at, sector)) {
            return;
        }
        for (int off = 0; off < 2048;) {
            int n = sector[off];
            if (n == 0 || off + n > 2048) {
                break;
            }
            const uint8_t* rec = &sector[off];
            int nameLen = rec[32];
            std::string name((const char*)rec + 33, nameLen);
            if (!(nameLen == 1 && (name[0] == 0 || name[0] == 1))) {
                size_t semi = name.find(';');
                if (semi != std::string::npos) {
                    name.resize(semi);
                }
                int elba = Le32(rec + 2);
                uint32_t esize = Le32(rec + 10);
                if (rec[25] & 2) {
                    Walk(disc, elba, esize, prefix + name + "/", files, depth + 1);
                } else {
                    files[prefix + name] = { elba, esize, at, off };
                }
            }
            off += n;
        }
    }
}

std::vector<uint8_t> ReadIsoFile(Disc* disc, const IsoFile& f)
{
    std::vector<uint8_t> out((f.size + 2047) / 2048 * 2048);
    for (uint32_t i = 0; i < out.size() / 2048; i++) {
        disc->data(f.lba + i, &out[i * 2048]);
    }
    out.resize(f.size);
    return out;
}

struct Overlay {
    std::string path;
    std::vector<uint8_t> data;
    IsoFile original;
    int lba;
};

std::vector<Overlay> s_overlays;
bool s_building;

} /* namespace */

bool UaRead(int lba, uint8_t* dest)
{
    for (const Overlay& o : s_overlays) {
        int sectors = (o.data.size() + 2047) / 2048;
        if (lba >= o.lba && lba < o.lba + sectors) {
            size_t at = (size_t)(lba - o.lba) * 2048;
            size_t n = std::min<size_t>(2048, o.data.size() - at);
            memcpy(dest, &o.data[at], n);
            memset(dest + n, 0, 2048 - n);
            return true;
        }
    }
    return false;
}

void UaPatchSector(int lba, uint8_t* sector)
{
    if (s_building) {
        return;
    }
    for (const Overlay& o : s_overlays) {
        if (o.original.recordLba != lba) {
            continue;
        }
        /* the record's extent and size, both-endian */
        uint8_t* rec = sector + o.original.recordOffset;
        uint32_t lbaValue = o.lba, size = o.data.size();
        for (int i = 0; i < 4; i++) {
            rec[2 + i] = (lbaValue >> (i * 8)) & 0xFF;
            rec[9 - i] = (lbaValue >> (i * 8)) & 0xFF;
            rec[10 + i] = (size >> (i * 8)) & 0xFF;
            rec[17 - i] = (size >> (i * 8)) & 0xFF;
        }
    }
}

bool UaInit(Disc* disc, const std::string& patchPath)
{
    FILE* f = fopen(patchPath.c_str(), "rb");
    if (f == nullptr) {
        Log("ua: no %s\n", patchPath.c_str());
        return false;
    }
    std::vector<uint8_t> data;
    uint8_t buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
        data.insert(data.end(), buf, buf + n);
    }
    fclose(f);
    std::vector<FilePatch> patches;
    if (!ParsePatch(data, patches)) {
        Log("ua: %s is not a patch\n", patchPath.c_str());
        return false;
    }

    s_building = true;
    uint8_t pvd[2048];
    std::map<std::string, IsoFile> files;
    if (disc->data(16, pvd)) {
        Walk(disc, Le32(pvd + 156 + 2), Le32(pvd + 156 + 10), "", files, 0);
    }

    /* the containers, each rebuilt once with all its entries' patches */
    std::map<std::string, std::vector<const FilePatch*>> byContainer;
    for (const FilePatch& p : patches) {
        byContainer[p.container].push_back(&p);
    }
    int next = VIRTUAL_LBA;
    bool ok = true;
    for (auto& [container, list] : byContainer) {
        auto it = files.find(container);
        if (it == files.end()) {
            Log("ua: %s is not on the disc\n", container.c_str());
            ok = false;
            continue;
        }
        std::vector<uint8_t> file = ReadIsoFile(disc, it->second);
        size_t offset = 0;
        for (const Builtin& b : BUILTINS) {
            if (container == b.name) {
                offset = 0x800 + (b.address - 0x80019000);
            }
        }
        std::vector<ArchiveEntry> entries;
        if (offset >= file.size() || !ParseArchive(file.data() + offset, file.size() - offset, entries)) {
            Log("ua: %s has no archive\n", container.c_str());
            ok = false;
            continue;
        }
        /* each file made from the disc's own (a source patched twice, in place and as a new file, starts from it both times) */
        std::map<std::string, std::vector<uint8_t>> originals;
        for (const ArchiveEntry& e : entries) {
            originals[e.name] = e.data;
        }
        int patched = 0;
        for (const FilePatch* p : list) {
            auto source = originals.find(p->source);
            if (source == originals.end()) {
                Log("ua: %s:%s is not there\n", container.c_str(), p->source.c_str());
                continue;
            }
            std::vector<uint8_t> data = source->second;
            if (!(p->kind == 'A' ? PatchMovie(data, *p) : PatchTmd(data, *p))) {
                Log("ua: %s:%s does not match the patch\n", container.c_str(), p->source.c_str());
                continue;
            }
            ArchiveEntry* target = nullptr;
            for (ArchiveEntry& e : entries) {
                if (e.name == p->target) {
                    target = &e;
                }
            }
            if (target == nullptr) {
                /* a new file, where the archive's search (PackedFiles.cpp: by name, case aside) finds it */
                size_t at = 0;
                while (at < entries.size() && strcasecmp(entries[at].name.c_str(), p->target.c_str()) < 0) {
                    at++;
                }
                entries.insert(entries.begin() + at, { p->target, data });
            } else {
                target->data = data;
            }
            patched++;
        }
        std::vector<uint8_t> archive = BuildArchive(entries);
        file.resize(offset);
        file.insert(file.end(), archive.begin(), archive.end());
        Overlay o { container, std::move(file), it->second, next };
        next += (o.data.size() + 2047) / 2048;
        Log("ua: %s, %d of %d files patched, %u bytes\n", container.c_str(), patched, (int)list.size(), (unsigned)o.data.size());
        ok &= patched == (int)list.size();
        s_overlays.push_back(std::move(o));
    }
    s_building = false;
    return ok;
}
