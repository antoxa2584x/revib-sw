"""
The Ukrainian translation, a language of its own (LANGUAGE_UKRAINIAN), and
the English version's own-CD words made the SD card's. For each model of the
English version that has words in it, the words' lines are taken out and new
ones drawn in their place (uafont.py): the Ukrainian ones go into new files
tagged 40 (the Ukrainian language's bit, FileSys.cpp) beside the English
ones; the language menu gets a sixth name, and its movies a place for it; the
line font gets the Cyrillic letters after its own. None of the game's data
goes into the result: it is a patch (ua.bin) of which lines go and which
come, which the Switch's host (port/nx/host/ua.cpp) applies to the files of
the player's own disc.

  translate.py <disc.bin> <ua.bin> [preview dir]

ua.bin, little-endian:
  "UAP2", u32 number of files
  a file: str container (a path on the disc), str source (a file of its archive, as on the disc),
          str target (the file made of it: the same, or a new one), u8 kind ('T' a model, 'A' a movie)
  a model's: u32 objects, then each:
             u16 index (0xFFFF: a new object, added at the end),
             u16 lines taken out, u16 each (indices of the object's primitives),
             u16 vertices added, i16 x, y, z each,
             u16 lines added, u16 v0, v1 each (indices with the object's own vertices first),
             u8 r, g, b, code, u8 flag of the lines added
  a movie's: u32 operations, then each: u8 op, then
             'M' (an object moved in every frame): u8 object, i16 x, y
             'C' (an object copied as another in every frame): u8 object, u8 copy, i16 x, y
             'F' (a frame added, a copy of one): u16 frame
             'U' (an object without its scale in a frame): u16 frame, u8 object
  str: u8 length, the bytes
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import tmd
import uafont
import vibfs

# how each container's models are seen: (horizontal axis, vertical axis, going down), 1-based, signed
XY = (1, 2)
ZY = (3, 2)

# container, entry, plane, {object: (English, Ukrainian, options)}
# options: "bubble" (the round letters of titles), "keep": components to keep besides a frame ("left": the leftmost)
T = [
    ("TITLE/FILES.PAK", "MENU/MODE/02_MODE.TMD", XY, {
        0: ("GAME", "ГРА", {}),
        1: ("HOW TO PLAY", "ЯК ГРАТИ", {}),
        2: ("LANGUAGE", "МОВА", {}),
    }),
    ("MAIN_T.EXE", "LOADING/03_LOADING.TMD", ZY, {2: ("LOADING", "ЗАВАНТАЖЕННЯ", {})}),
    ("MAIN_G.EXE", "LOADING/03_LOADING.TMD", ZY, {2: ("LOADING", "ЗАВАНТАЖЕННЯ", {})}),
    ("MAIN_K.EXE", "LOADING/03_LOADING.TMD", ZY, {2: ("LOADING", "ЗАВАНТАЖЕННЯ", {})}),
    ("GAME/02_FILES.PAK", "TITLE/MA/02_MA.TMD", XY, {
        1: ("Play with\nthe vib-ribbon\ndisc", "Грати з диском\nvib-ribbon", {}),
        2: ("Play with\nmy own choice\nof CD", "Музика\nз SD-картки", {}),
        3: ("Options", "Опції", {}),
        4: ("Back", "Назад", {}),
        5: ("game", "гра", {"bubble": 1}),
    }),
    ("GAME/02_FILES.PAK", "TITLE/AGAIN/02_AG.TMD", XY, {
        1: ("Go on,\ntry again!", "Ну ж бо,\nще раз!", {}),
        2: ("Quit", "Вийти", {}),
        3: ("bronze", "бронза", {"bubble": 1}),
        6: ("silver", "срібло", {"bubble": 1}),
        7: ("gold", "золото", {"bubble": 1}),
        8: ("single\ntrack", "один\nтрек", {"bubble": 1}),
        9: ("all\ntracks", "усі\nтреки", {"bubble": 1}),
        10: ("auto", "авто", {"bubble": 1}),
        11: ("Bronze", "Бронза", {}),
        12: ("Silver", "Срібло", {}),
        13: ("Gold", "Золото", {}),
        14: ("speed", "швидкість", {"bubble": 1}),
    }),
    ("GAME/02_FILES.PAK", "TITLE/AL/02_AL.TMD", XY, {
        0: ("= Back", "B = Назад", {}),
        1: ("Insert\na music CD", "Оберіть музику\nна SD-картці", {}),
        2: ("Insert\nvib-ribbon disk", "Вставте\nдиск vib-ribbon", {}),
        4: ("Checking...", "Перевірка...", {}),
    }),
    ("GAME/02_FILES.PAK", "TITLE/CD/02_CD.TMD", XY, {
        1: ("Change the\nCD", "Змінити\nмузику", {}),
        2: ("Keep the\ncurrent CD", "Залишити\nцю музику", {}),
        3: ("Back", "Назад", {}),
        4: ("CD", "SD", {"bubble": 1}),
    }),
    ("GAME/02_FILES.PAK", "TITLE/END/02_CL_OV.TMD", XY, {
        6: ("bonus", "бонус", {"bubble": 1}),
        28: ("clear!", "пройдено!", {"bubble": 1}),
        29: ("gameover!", "кінець гри!", {"bubble": 1}),
        63: ("sec.", "сек.", {}),
    }),
    ("GAME/02_FILES.PAK", "TITLE/HISCORE/02_HI.TMD", XY, {
        3: ("high score", "рекорди", {"bubble": 1}),
        6: ("Bronze", "Бронза", {}),
        7: ("Back", "Назад", {}),
        39: ("sec.", "сек.", {}),
        40: ("bronze", "бронза", {}),
        41: ("silver", "срібло", {}),
        42: ("gold", "золото", {}),
        43: ("All\ntracks", "Усі\nтреки", {}),
        44: ("Gold", "Золото", {}),
        45: ("Single\ntrack", "Один\nтрек", {}),
        46: ("Speed", "Швидкість", {}),
        47: ("Silver", "Срібло", {}),
    }),
    ("GAME/02_FILES.PAK", "TITLE/MODE/02_MDU.TMD", XY, {
        1: ("Single track", "Один трек", {}),
        2: ("All tracks", "Усі треки", {}),
        3: ("Speed", "Швидкість", {}),
        4: ("Auto", "Авто", {}),
        5: ("High score", "Рекорди", {}),
        6: ("Back", "Назад", {}),
        7: ("my own\nCD", "моя\nмузика", {"bubble": 1}),
    }),
    ("GAME/02_FILES.PAK", "TITLE/MODE/02_MDV.TMD", XY, {
        1: ("Bronze\n(easy)", "Бронза\n(легко)", {}),
        2: ("Silver\n(normal)", "Срібло\n(середньо)", {}),
        3: ("Gold\n(hard)", "Золото\n(важко)", {}),
        4: ("High scores", "Рекорди", {}),
        5: ("Back", "Назад", {}),
        6: ("vib-\nribbon\ndisc", "диск\nvib-\nribbon", {"bubble": 1}),
    }),
    ("GAME/02_FILES.PAK", "TITLE/OPTION/02_OP.TMD", XY, {
        1: ("OFF", "ВИМК", {}),
        2: ("ON", "УВІМК", {}),
        3: ("OFF", "ВИМК", {}),
        4: ("ON", "УВІМК", {}),
        5: ("Sound effects", "Звукові ефекти", {}),
        6: ("Vibration", "Вібрація", {}),
        7: ("Back", "Назад", {}),
        8: ("options", "опції", {"bubble": 1}),
    }),
    ("GAME/02_FILES.PAK", "TITLE/SPEED/02_MD_SPD.TMD", XY, {
        1: ("Bronze\n(easy)", "Бронза\n(легко)", {}),
        2: ("Silver\n(normal)", "Срібло\n(середньо)", {}),
        3: ("Gold\n(hard)", "Золото\n(важко)", {}),
        4: ("Back", "Назад", {}),
        5: ("speed", "швидкість", {"bubble": 1}),
    }),
    ("GAME/02_FILES.PAK", "TITLE/TRK/02_TRK.TMD", XY, {
        2: ("Back", "Назад", {}),
        3: ("Hmm, which track?", "Хм, який трек?", {}),
    }),
    ("GAME/02_FILES.PAK", "MESSAGE/02_ROUND.TMD", XY, {
        0: ("Round 1", "Раунд 1", {}),
        1: ("Round 2", "Раунд 2", {}),
    }),
    ("GAME/02_FILES.PAK", "MESSAGE/02_AUTO.TMD", XY, {0: ("Auto", "Авто", {})}),
    ("GAME/02_FILES.PAK", "METERS/02_SPD_LBL.TMD", XY, {0: ("Target speed", "Цільова швидкість", {"keep": "left"})}),
    ("KIOSK/02_FILES.PAK", "MOVIE/KIOSK1/02_K1_PT.TMD", XY, {
        2: ("x", "A", {"inside_loop": 1, "plane": ZY}),
        5: ("La la la la-\noh, what fun!", "Ла-ла-ла-ла,\nяк весело!", {}),
        6: ("Whoops!", "Ой-ой!", {}),
        7: ("That was close.", "Ледь не впав.", {}),
        8: ("vib-ribbon is a game where\nyou press the buttons", "vib-ribbon - це гра, де\nтреба тиснути кнопки,", {}),
        9: ("that match the\nsound-generated shapes", "що відповідають\nфігурам зі звуку", {}),
        10: ("Aahhhhhhhhh!", "А-а-а-а-а-а!", {}),
        11: ("This is what happens\nwhen you make a mistake", "Ось що буває,\nколи помиляєшся", {}),
        12: ("No problem,\nyou can still make it!", "Нічого,\nти ще встигнеш!", {}),
        13: ("vib-ribbon only\nuses 4 buttons.", "У vib-ribbon\nлише 4 кнопки.", {}),
        14: ("It's really\nsimple!", "Це справді\nпросто!", {}),
    }),
    ("KIOSK/02_FILES.PAK", "MOVIE/KIOSK2/02_K2_PT.TMD", ZY, {
        20: ("x", "A", {"inside_loop": 1}),
        0: ("Look out! There's a\nlot coming this way!", "Обережно! Сюди\nстільки всього летить!", {}),
        1: ("Press the\nbutton now", "Тисни\nкнопку зараз", {}),
        2: ("and you'll\njump right over.", "і ти\nперестрибнеш.", {}),
        3: ("Press 'L' for blocks.", "Блоки - кнопка L.", {}),
        4: ("Here comes a pit", "Попереду яма", {}),
        5: ("Press 'Down'", "Тисни «Вниз»", {}),
        6: ("Press 'Down' for pits", "Ями - кнопка «Вниз»", {}),
        7: ("Look, a loop!", "Дивись, петля!", {}),
        8: ("Press 'R' for loops", "Петлі - кнопка R", {}),
        9: ("Next one is a wave", "Далі - хвиля", {}),
        10: ("Press 'X' for waves", "Хвилі - кнопка A", {}),
        11: ("Phew,\nI'm shattered", "Фух,\nя геть видихся", {}),
        12: ("But, it's not\nover yet!", "Але це ще\nне кінець!", {}),
    }),
    ("KIOSK/02_FILES.PAK", "MOVIE/KIOSK3/02_K3_PT.TMD", ZY, {
        0: ("Hey?\nwhat's this shape?", "Гей?\nЩо це за фігура?", {}),
        1: ("Hang on!", "Стривай!", {}),
        2: ("It's a block and pit\ntogether", "Це блок і яма\nразом", {}),
        3: ("Press 'L' and 'Down'\nat the same time", "Тисни L і «Вниз»\nодночасно", {}),
        4: ("Press 'L' and 'Down'", "Тисни L і «Вниз»", {}),
        5: ("I see!", "Зрозуміло!", {}),
        6: ("Oooh no! There're\nloads coming!", "Ой ні! Їх\nціла купа!", {}),
        7: ("Check the instructions\nfor more", "Більше -\nв інструкції", {}),
        8: ("OK, time to try", "Гаразд, час спробувати", {}),
        9: ("the 'bronze' course!!", "трасу «бронза»!!", {}),
    }),
]

# the line font's new letters, in this order after its own 113 objects (Font.cpp's port table: CP1251)
FONT_CHARS = "".join(chr(c) for c in range(0x410, 0x450)) + "ҐґЄєІіЇї«»"
FONT_ENTRY = ("GAME/02_FILES.PAK", "FONT/FE_FONT.TMD")


def components(obj, prim_ids):
    """the lines (primitive indices) joined by their points, as groups"""
    parent = {}

    def find(a):
        while parent.setdefault(a, a) != a:
            parent[a] = parent[parent[a]]
            a = parent[a]
        return a

    for i in prim_ids:
        a, b = obj.prims[i].line()
        pa, pb = tuple(obj.verts[a]), tuple(obj.verts[b])
        parent[find(pa)] = find(pb)
    groups = {}
    for i in prim_ids:
        a, _ = obj.prims[i].line()
        groups.setdefault(find(tuple(obj.verts[a])), []).append(i)
    return list(groups.values())


def project(v, plane):
    h, w = plane
    return v[abs(h) - 1] * (1 if h > 0 else -1), v[abs(w) - 1] * (1 if w > 0 else -1)


def box(obj, ids, plane):
    pts = [project(obj.verts[v], plane) for i in ids for v in obj.prims[i].line()]
    return min(p[0] for p in pts), min(p[1] for p in pts), max(p[0] for p in pts), max(p[1] for p in pts)


def is_loop(obj, ids):
    deg = {}
    for i in ids:
        for v in obj.prims[i].line():
            k = tuple(obj.verts[v])
            deg[k] = deg.get(k, 0) + 1
    return len(ids) >= 6 and all(d == 2 for d in deg.values())


def patch_object(obj, english, ukrainian, opts, plane):
    plane = opts.get("plane", plane)
    """(lines taken out, vertices added, lines added, colour, flag) for an object"""
    lines = [i for i, p in enumerate(obj.prims) if p.line() is not None]
    groups = components(obj, lines)
    full = box(obj, lines, plane)
    area = lambda b: (b[2] - b[0]) * (b[3] - b[1])
    frame = None
    big = max(groups, key=lambda g: area(box(obj, g, plane)))
    if not opts.get("bubble") and is_loop(obj, big) and area(box(obj, big, plane)) > 0.5 * area(full) and len(groups) > 1:
        frame = big
    keep = set(frame or [])
    if opts.get("keep") == "left":
        rest = [g for g in groups if g is not frame]
        left = min(rest, key=lambda g: box(obj, g, plane)[0])
        keep |= set(left)
    if opts.get("inside_loop"):
        # a button's sign in its outline (the PlayStation's cross in a circle): only what is inside goes
        frame = None

        def inside(g):
            b = box(obj, g, plane)
            cx, cy = (b[0] + b[2]) / 2, (b[1] + b[3]) / 2
            for l in groups:
                lb = box(obj, l, plane)
                if l is not g and area(lb) > 2 * area(b) and lb[0] < cx < lb[2] and lb[1] < cy < lb[3]:
                    return True
            return False
        keep = set(i for g in groups if not inside(g) for i in g)
    text = [i for i in lines if i not in keep]
    tb = box(obj, text, plane)
    tw, th = tb[2] - tb[0], tb[3] - tb[1]
    en_lines = english.count("\n") + 1
    ua_lines = ukrainian.count("\n") + 1

    gap = 3.4 if opts.get("bubble") else uafont.GAP
    polys, _ = uafont.layout(ukrainian, gap=gap)
    if opts.get("bubble"):
        polys = uafont.outline(polys, radius=1.0)
    ux0 = min(x for p in polys for x, _ in p)
    ux1 = max(x for p in polys for x, _ in p)
    uy0 = min(y for p in polys for _, y in p)
    uy1 = max(y for p in polys for _, y in p)
    uw, uh = ux1 - ux0, uy1 - uy0

    # the room: the English text's, wider inside a frame, taller if there are more lines
    room_w, room_h = tw, th
    if frame:
        fb = box(obj, frame, plane)
        room_w = max(tw, 0.7 * (fb[2] - fb[0]))
        if ua_lines > en_lines:
            room_h = max(th, 0.62 * (fb[3] - fb[1]))
    else:
        room_w = tw
        if ua_lines > en_lines:
            room_h = th * (ua_lines / en_lines) ** 0.5
    # the English letters' size: no bigger than that
    en_cap = th / ((en_lines - 1) * uafont.LINE / 10 + 1.3)
    sy = min(room_h / uh, en_cap / 10 * 1.05) if not opts.get("bubble") else room_h / uh
    if frame:
        sy *= 0.9
    sx = min(sy, room_w / uw)
    if sx < 0.62 * sy:
        sy = sx / 0.62
    cx, cy = (tb[0] + tb[2]) / 2, (tb[1] + tb[3]) / 2
    if opts.get("keep") == "left":
        # beside the picture kept: from where the words began
        cx = tb[0] + uw * sx / 2

    # depth: where the English words were
    h, v = plane
    depth_axis = ({1, 2, 3} - {abs(h), abs(v)}).pop()
    depths = sorted(obj.verts[vv][depth_axis - 1] for i in text for vv in obj.prims[i].line())
    depth = depths[len(depths) // 2]

    verts, new_lines = [], []
    base = len(obj.verts)
    for p in polys:
        first = None
        for k, (x, y) in enumerate(p):
            mx = cx + (x - (ux0 + ux1) / 2) * sx
            my = cy - (y - (uy0 + uy1) / 2) * sy
            v3 = [0, 0, 0]
            v3[abs(h) - 1] = mx * (1 if h > 0 else -1)
            v3[abs(v) - 1] = my * (1 if v > 0 else -1)
            v3[depth_axis - 1] = depth
            verts.append(tuple(int(round(c)) for c in v3))
            idx = base + len(verts) - 1
            if k > 0:
                new_lines.append((idx - 1, idx))
    template = obj.prims[text[0]]
    return text, verts, new_lines, template.color, template.flag


def font_objects(font):
    """the line font's Cyrillic letters, as objects like its own"""
    ref = font.objects[10]  # "A": 46 wide, 178 high, its baseline at y = 89
    color = ref.prims[0].color
    flag = ref.prims[0].flag
    kx, ky = 46 / 3, 178 / 10
    out = []
    for ch in FONT_CHARS:
        width, polys = uafont.G[ch]
        verts, lines = [], []
        for p in polys:
            for k, (x, y) in enumerate(p):
                verts.append((int(round((x - width / 2) * kx)), int(round(89 - y * ky)), 0))
                if k > 0:
                    lines.append((len(verts) - 2, len(verts) - 1))
        out.append((verts, lines, color, flag))
    return out


# the English version's words for its own CD, the SD card's now (in place: container, entry, plane, {object: ...})
EN = [
    ("GAME/02_FILES.PAK", "TITLE/MA/02_MA.TMD", XY, {
        2: ("Play with\nmy own choice\nof CD", "Play with music\nfrom the SD card", {}),
    }),
    ("GAME/02_FILES.PAK", "TITLE/AL/02_AL.TMD", XY, {
        0: ("= Back", "B = Back", {}),
        1: ("Insert\na music CD", "Choose music\non the SD card", {}),
    }),
    ("GAME/02_FILES.PAK", "TITLE/CD/02_CD.TMD", XY, {
        1: ("Change the\nCD", "Change the\nmusic", {}),
        2: ("Keep the\ncurrent CD", "Keep the\ncurrent music", {}),
        4: ("CD", "SD", {"bubble": 1}),
    }),
    ("GAME/02_FILES.PAK", "TITLE/MODE/02_MDU.TMD", XY, {
        7: ("my own\nCD", "my SD\nmusic", {"bubble": 1}),
    }),
    # the Switch's buttons for the PlayStation's: B goes back (Triangle), A is Cross
    ("KIOSK/02_FILES.PAK", "MOVIE/KIOSK1/02_K1_PT.TMD", XY, {
        2: ("x", "A", {"inside_loop": 1, "plane": ZY}),
    }),
    ("KIOSK/02_FILES.PAK", "MOVIE/KIOSK2/02_K2_PT.TMD", ZY, {
        10: ("Press 'X' for waves", "Press 'A' for waves", {}),
        20: ("x", "A", {"inside_loop": 1}),
    }),
]

# the language menu: its sixth name, made like ITALIANO (object 4: the second row's are drawn below their origin), and its places
LANG = ("TITLE/FILES.PAK", "MENU/LANG/LANG.TMD", 4, "ITALIANO", "УКРАЇНСЬКА")
# the second row of three, like the first: FRANÇAIS, ITALIANO, then УКРАЇНСЬКА
ROW2_Y = 1340
COLUMNS = (-1293, 24, 1423)
LANG_MOVIES = [
    ("MENU/LANG/SELECT.ANM", [("M", 3, COLUMNS[0], ROW2_Y), ("M", 4, COLUMNS[1], ROW2_Y), ("C", 4, 5, COLUMNS[2], ROW2_Y),
                              ("F", 4), ("U", 4, 5), ("U", 5, 4)]),
    ("MENU/LANG/SCALE.ANM", [("M", 3, COLUMNS[0], ROW2_Y), ("M", 4, COLUMNS[1], ROW2_Y), ("C", 4, 5, COLUMNS[2], ROW2_Y)]),
]


def ukrainian_name(entry):
    """the Ukrainian file of an English one: tagged 40"""
    d, base = entry.rsplit("/", 1)
    if base[2:3] == "_" and all(c in "0123456789ABCDEF" for c in base[:2]):
        base = base[3:]
    return d + "/40_" + base


def s(text):
    b = text.encode("utf-8")
    return struct.pack("<B", len(b)) + b


def model_patch(model, objs, plane):
    """a model's patch and the model patched (for the pictures)"""
    body = struct.pack("<I", len(objs))
    for index, (en, ua, opts) in sorted(objs.items()):
        removed, verts, lines, color, flag = patch_object(model.objects[index], en, ua, opts, plane)
        body += struct.pack("<HH", index, len(removed)) + b"".join(struct.pack("<H", i) for i in removed)
        body += struct.pack("<H", len(verts)) + b"".join(struct.pack("<hhh", *v) for v in verts)
        body += struct.pack("<H", len(lines)) + b"".join(struct.pack("<HH", *l) for l in lines)
        body += bytes(color) + struct.pack("<B", flag)
        o = model.objects[index]
        o.prims = [p for i, p in enumerate(o.prims) if i not in set(removed)]
        o.verts = o.verts + verts
        o.prims += [tmd.Prim(tmd.LINE_F2, color, l, flag) for l in lines]
    return body


def new_objects_patch(objects):
    body = struct.pack("<I", len(objects))
    for verts, lines, color, flag in objects:
        body += struct.pack("<HH", 0xFFFF, 0) + struct.pack("<H", len(verts)) + b"".join(struct.pack("<hhh", *v) for v in verts)
        body += struct.pack("<H", len(lines)) + b"".join(struct.pack("<HH", *l) for l in lines)
        body += bytes(color) + struct.pack("<B", flag)
    return body


def movie_patch(ops):
    body = struct.pack("<I", len(ops))
    for op in ops:
        body += op[0].encode()
        if op[0] == "M":
            body += struct.pack("<Bhh", op[1], op[2], op[3])
        elif op[0] == "C":
            body += struct.pack("<BBhh", op[1], op[2], op[3], op[4])
        elif op[0] == "F":
            body += struct.pack("<H", op[1])
        elif op[0] == "U":
            body += struct.pack("<HB", op[1], op[2])
    return body


def main():
    disc = vibfs.Disc(sys.argv[1])
    files = {}
    for path, data in vibfs.files(disc):
        files[path] = data
    entries = []  # (container, source, target, kind, body)
    previews = []
    for container, entry, plane, objs in T:
        model = tmd.Tmd.parse(files[container + ":" + entry])
        entries.append((container, entry, ukrainian_name(entry), "T", model_patch(model, objs, plane)))
        previews.append(("ua", container, entry, model, plane))
    for container, entry, plane, objs in EN:
        model = tmd.Tmd.parse(files[container + ":" + entry])
        entries.append((container, entry, entry, "T", model_patch(model, objs, plane)))
        previews.append(("en", container, entry, model, plane))

    # the language menu's sixth name: ITALIANO's object redrawn, as a new object
    container, entry, like, en, ua = LANG
    model = tmd.Tmd.parse(files[container + ":" + entry])
    template = model.objects[like]
    removed, verts, lines, color, flag = patch_object(template, en, ua, {}, XY)
    base = len(template.verts)
    new = ([v for v in verts], [(a - base, b - base) for a, b in lines], color, flag)
    entries.append((container, entry, entry, "T", new_objects_patch([new])))
    model.objects.append(tmd.Obj(new[0], [], [tmd.Prim(tmd.LINE_F2, color, l, flag) for l in new[1]]))
    previews.append(("ua", container, entry, model, XY))
    for movie, ops in LANG_MOVIES:
        entries.append((container, movie, movie, "A", movie_patch(ops)))

    # the font
    font = tmd.Tmd.parse(files[FONT_ENTRY[0] + ":" + FONT_ENTRY[1]])
    glyphs = font_objects(font)
    entries.append((FONT_ENTRY[0], FONT_ENTRY[1], FONT_ENTRY[1], "T", new_objects_patch(glyphs)))
    for verts, lines, color, flag in glyphs:
        font.objects.append(tmd.Obj(verts, [], [tmd.Prim(tmd.LINE_F2, color, l, flag) for l in lines]))

    out = bytearray(b"UAP2") + struct.pack("<I", len(entries))
    for container, source, target, kind, body in entries:
        out += s(container) + s(source) + s(target) + kind.encode() + body
    open(sys.argv[2], "wb").write(out)
    print("%s: %d files, %d bytes" % (sys.argv[2], len(entries), len(out)))

    if len(sys.argv) > 3:
        os.makedirs(sys.argv[3], exist_ok=True)
        for lang, container, entry, model, plane in previews:
            name = (lang + "_" + container.split("/")[0] + "_" + entry).replace("/", "_")
            tmd.render_sheet(model, os.path.join(sys.argv[3], name + ".png"),
                             cols=6 if len(model.objects) > 20 else 4, cell=300 if len(model.objects) > 20 else 360,
                             axes=plane if plane != XY else None)
        font.objects = font.objects[113:]
        tmd.render_sheet(font, os.path.join(sys.argv[3], "FONT.png"), cols=12, cell=120)


if __name__ == "__main__":
    main()
