"""
The game's files on its disc image: the ISO 9660 file system of the data
track (MODE2/2352) and the archives (files.pak, and the one linked into each
executable), listed or extracted.

  vibfs.py list <disc.bin>
  vibfs.py extract <disc.bin> <out dir>
"""
import os
import struct
import sys

SECTOR = 2352
DATA = 24

# the archive linked into each executable: its address (boot.cpp's port_builtin_archive)
BUILTIN = {"MAIN_T.EXE": 0x8001A2BC, "MAIN_G.EXE": 0x8001E408, "MAIN_K.EXE": 0x8001A0C8}


class Disc:
    def __init__(self, path):
        self.f = open(path, "rb")

    def sector(self, lba):
        self.f.seek(lba * SECTOR + DATA)
        return self.f.read(2048)

    def read(self, lba, size):
        return b"".join(self.sector(lba + i) for i in range((size + 2047) // 2048))[:size]

    def walk(self, lba=None, size=None, prefix=""):
        if lba is None:
            pvd = self.sector(16)
            root = pvd[156:190]
            lba, size = struct.unpack_from("<I", root, 2)[0], struct.unpack_from("<I", root, 10)[0]
        data = self.read(lba, size)
        at = 0
        while at < len(data):
            n = data[at]
            if n == 0:
                at = (at // 2048 + 1) * 2048
                continue
            rec = data[at:at + n]
            at += n
            name_len = rec[32]
            name = rec[33:33 + name_len]
            if name in (b"\0", b"\1"):
                continue
            name = name.decode("ascii").split(";")[0]
            elba, esize = struct.unpack_from("<I", rec, 2)[0], struct.unpack_from("<I", rec, 10)[0]
            if rec[25] & 2:
                yield from self.walk(elba, esize, prefix + name + "/")
            else:
                yield prefix + name, elba, esize


def archive(data):
    """an archive's files: (name, contents)"""
    count = struct.unpack_from("<i", data, 0)[0]
    for i in range(count):
        off = struct.unpack_from("<i", data, 4 + i * 4)[0]
        end = data.index(b"\0", off)
        name = data[off:end].decode("latin-1")
        at = off + ((end - off) // 4 + 1) * 4
        size = struct.unpack_from("<I", data, at)[0]
        yield name, data[at + 4:at + 4 + size]


def files(disc):
    """every file: (path, contents), the archives' files as archive:name"""
    for path, lba, size in disc.walk():
        data = disc.read(lba, size)
        yield path, data
        base = os.path.basename(path)
        if base.lower().endswith("files.pak"):
            for name, contents in archive(data):
                yield path + ":" + name, contents
        if base in BUILTIN:
            offset = 0x800 + (BUILTIN[base] - 0x80019000)
            for name, contents in archive(data[offset:]):
                yield path + ":" + name, contents


if __name__ == "__main__":
    disc = Disc(sys.argv[2])
    if sys.argv[1] == "list":
        for path, data in files(disc):
            print("%8d %s" % (len(data), path))
    else:
        out = sys.argv[3]
        for path, data in files(disc):
            dest = os.path.join(out, path.replace(":", "@"))
            os.makedirs(os.path.dirname(dest), exist_ok=True)
            if not path.endswith(".pak") and not path.endswith(".EXE"):
                open(dest, "wb").write(data)
