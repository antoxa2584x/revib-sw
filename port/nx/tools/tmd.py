"""
The game's TMD models as TmdLineObj (src/game/TmdLineObj.cpp) reads them:
objects of vertices and primitives (lines, flat quadrangles drawn as the line
from their first vertex to their last, flat triangles that are markers),
read, written, and drawn into pictures.
"""
import struct

LINE_F2 = 0x40
F3_NOLIGHT = 0x21
F4_NOLIGHT = 0x29


class Prim:
    """a primitive: its mode, colour (r, g, b, code) and vertex indices"""

    def __init__(self, mode, color, verts, flag=0, olen=None):
        self.mode = mode
        self.color = color
        self.verts = list(verts)
        self.flag = flag
        self.olen = olen

    def line(self):
        """the line it draws, or None"""
        if self.mode == LINE_F2:
            return self.verts[0], self.verts[1]
        if self.mode == F4_NOLIGHT:
            return self.verts[0], self.verts[3]
        return None

    def is_marker(self):
        return self.mode == F3_NOLIGHT and self.color[0] == 0 and self.color[1] == 0 and self.color[2] in (0, 1)


class Obj:
    def __init__(self, verts, normals, prims, scale=0):
        self.verts = verts      # [(x, y, z)]
        self.normals = normals  # [(x, y, z)]
        self.prims = prims
        self.scale = scale

    def lines(self):
        return [p.line() + (p.color,) for p in self.prims if p.line() is not None]


class Tmd:
    def __init__(self, objects, id=0x41, flags=0):
        self.objects = objects
        self.id = id
        self.flags = flags

    @staticmethod
    def parse(data):
        id, flags, count = struct.unpack_from("<III", data, 0)
        base = 12
        objects = []
        for i in range(count):
            vtop, nv, ntop, nn, ptop, np_, scale = struct.unpack_from("<IIIIIIi", data, base + i * 28)
            verts = [struct.unpack_from("<hhh", data, base + vtop + j * 8) for j in range(nv)]
            normals = [struct.unpack_from("<hhh", data, base + ntop + j * 8) for j in range(nn)]
            prims = []
            at = base + ptop
            for j in range(np_):
                olen, ilen, flag, mode = struct.unpack_from("<BBBB", data, at)
                body = data[at + 4:at + 4 + ilen * 4]
                color = tuple(body[0:4])
                if mode == LINE_F2:
                    vs = struct.unpack_from("<hh", body, 4)
                elif mode == F3_NOLIGHT:
                    vs = struct.unpack_from("<hhh", body, 4)
                elif mode == F4_NOLIGHT:
                    vs = struct.unpack_from("<hhhh", body, 4)
                else:
                    raise ValueError("primitive mode 0x%X" % mode)
                prims.append(Prim(mode, color, vs, flag, olen))
                at += 4 + ilen * 4
            objects.append(Obj(verts, normals, prims, scale))
        return Tmd(objects, id, flags)

    def build(self):
        count = len(self.objects)
        table = bytearray()
        blobs = bytearray()
        start = count * 28  # offsets are from the object table
        for o in self.objects:
            vtop = start + len(blobs)
            for v in o.verts:
                blobs += struct.pack("<hhhh", int(v[0]), int(v[1]), int(v[2]), 0)
            ntop = start + len(blobs)
            for n in o.normals:
                blobs += struct.pack("<hhhh", int(n[0]), int(n[1]), int(n[2]), 0)
            ptop = start + len(blobs)
            for p in o.prims:
                if p.mode == LINE_F2:
                    body = bytes(p.color) + struct.pack("<hh", *p.verts)
                    olen = 3
                elif p.mode == F3_NOLIGHT:
                    body = bytes(p.color) + struct.pack("<hhhh", *p.verts, 0)
                    olen = 4
                else:
                    body = bytes(p.color) + struct.pack("<hhhh", *p.verts)
                    olen = 5
                blobs += struct.pack("<BBBB", p.olen if p.olen is not None else olen, len(body) // 4, p.flag, p.mode) + body
            table += struct.pack("<IIIIIIi", vtop, len(o.verts), ntop, len(o.normals), ptop, len(o.prims), o.scale)
        return struct.pack("<III", self.id, self.flags, count) + bytes(table) + bytes(blobs)


def bounds(tmd, objects=None):
    xs, ys = [], []
    for i, o in enumerate(tmd.objects):
        if objects is not None and i not in objects:
            continue
        for a, b, _ in o.lines():
            for v in (o.verts[a], o.verts[b]):
                xs.append(v[0])
                ys.append(v[1])
    return min(xs), min(ys), max(xs), max(ys)


PALETTE = [(255, 255, 255), (255, 90, 90), (90, 255, 90), (90, 160, 255), (255, 220, 60), (255, 90, 255),
           (60, 230, 230), (255, 150, 60), (170, 120, 255), (150, 255, 170)]


def render(tmd, path, size=1024, label=True, objects=None, colors=True):
    """a picture of the models' lines seen from the front (x right, y down), each object its colour"""
    from PIL import Image, ImageDraw
    x0, y0, x1, y1 = bounds(tmd, objects)
    w, h = max(1, x1 - x0), max(1, y1 - y0)
    k = (size - 40) / max(w, h)
    img = Image.new("RGB", (int(w * k) + 40, int(h * k) + 40), (0, 0, 0))
    d = ImageDraw.Draw(img)
    for i, o in enumerate(tmd.objects):
        if objects is not None and i not in objects:
            continue
        c = PALETTE[i % len(PALETTE)] if colors else (255, 255, 255)
        for a, b, _ in o.lines():
            va, vb = o.verts[a], o.verts[b]
            d.line([(20 + (va[0] - x0) * k, 20 + (va[1] - y0) * k), (20 + (vb[0] - x0) * k, 20 + (vb[1] - y0) * k)], fill=c, width=2)
        if label and o.verts:
            vx = [v[0] for v in o.verts]
            vy = [v[1] for v in o.verts]
            d.text((20 + (min(vx) - x0) * k, 20 + (min(vy) - y0) * k - 12), str(i), fill=c)
    img.save(path)


def render_sheet(tmd, path, cell=360, cols=4, axes=None):
    """a picture of each object on its own, in a grid, with its number"""
    from PIL import Image, ImageDraw
    n = len(tmd.objects)
    rows = (n + cols - 1) // cols
    img = Image.new("RGB", (cols * cell, rows * cell), (0, 0, 0))
    d = ImageDraw.Draw(img)
    for i, o in enumerate(tmd.objects):
        cx, cy = (i % cols) * cell, (i // cols) * cell
        d.rectangle([cx, cy, cx + cell - 1, cy + cell - 1], outline=(60, 60, 60))
        d.text((cx + 4, cy + 2), "%d: %d lines" % (i, len(o.lines())), fill=(255, 255, 0))
        lines = o.lines()
        if not lines:
            continue
        pts3 = [o.verts[v] for a, b, _ in lines for v in (a, b)]
        ax, ay = axes or plane(pts3)
        P = lambda v: (v[abs(ax) - 1] * (1 if ax > 0 else -1), v[abs(ay) - 1] * (1 if ay > 0 else -1)) if axes else (v[ax], v[ay])
        pts = [P(p) for p in pts3]
        x0, x1 = min(p[0] for p in pts), max(p[0] for p in pts)
        y0, y1 = min(p[1] for p in pts), max(p[1] for p in pts)
        k = (cell - 30) / max(1, x1 - x0, y1 - y0)
        for a, b, c in lines:
            va, vb = P(o.verts[a]), P(o.verts[b])
            d.line([(cx + 15 + (va[0] - x0) * k, cy + 20 + (va[1] - y0) * k),
                    (cx + 15 + (vb[0] - x0) * k, cy + 20 + (vb[1] - y0) * k)], fill=(c[0], c[1], c[2]) if any(c[:3]) else (255, 255, 255), width=2)
    img.save(path)


def plane(points):
    """the two axes the points spread over most (an object may lie in the y-z plane)"""
    spans = [max(p[i] for p in points) - min(p[i] for p in points) for i in range(3)]
    order = sorted(range(3), key=lambda i: -spans[i])[:2]
    return sorted(order)
