"""Interface coop dans les layouts du jeu : Pack/Bootup.pack > Layout/Common.sblarc, modifie en une fois.

1. Icone du partenaire sur la carte : la fleche du joueur (Link), recoloree, a la place du tampon « feuille ».
2. Deux textes du partenaire (plugin partner_ui.cpp, reglage partner_hud_ingame=) :
   - PauseMenuInfo_00.bflyt : tekstvak T_CoopPartner_00 (tekst-ID @T_CoopP_00, 64 tekens), onderaan links in
     het pauzemenu (kind van N_TitleBarDown_00, op (-600, -318), links uitgelijnd) : « Naam · online » ;
   - AppMap_00.bflyt en AppMapDungeon_00.bflyt (de kaart, die ook de minimap is) : tekstvak T_CoopDist_00
     (tekst-ID @T_CDst_00, 24 tekens), gecentreerd onder de minimap (zie TEXTS) : « 120 m NO ». De plugin maakt
     het leeg op de grote kaart.
   Kopie van een tekstvak van het spel (T_Rupee_00 uit hetzelfde bestand, T_Time_01 uit PaTime_00 : lettertype
   NormalS_00, witte tekst) met een eigen materiaal (kopie, nieuwe naam) en een eigen tekst-ID. De plugin vindt ze via
   de functie van het spel die tekst op « @<id> » zet (main+0xe849a0) ; zonder dit bestand doet hij niets.
   De levensbalk boven de partner gebruikt PaEnemyGauge_00 zoals het is (niets te veranderen).

Le module map_marker du plugin pose un tampon icone 34 (feuille) a la position du partenaire. Ce script
remplace, dans la RomFS de l'utilisateur, les textures de ce tampon par la fleche du joueur de la carte
(Nt_MapPlayerIconNew_00^s et son ombre Nt_MapPlayerIconNewSh_00^s), en orange vif au lieu du jaune.
Rien n'est dessine ni livre : tout vient du jeu de l'utilisateur et reste dans son dossier genere.

Ou sont les textures (lu sur la RomFS 1.9.0, 2026-12-20) : Pack/Bootup.pack > Layout/Common.sblarc (Yaz0)
> timg/__Combined.bntx (927 textures). Le tampon est dessine par :
  - carte et mini-carte : PaMapIcon_00.bflyt, P_StampIcon_00 (« MassDrawOn »), atlas
    Nt_MapStampIconMarge_00^f (288x32, R8G8, 9 cases de 32 : epee, arc, bouclier, marmite, etoile,
    coffre, crane, feuille, gemme = icones 27 a 35) ; case 7 = feuille ;
  - tampon survole sur la carte : PaMapIconBtn_00 (Nt_StampIconLeafL_00^s + ShL, 72x72, BC4) ;
  - liste des tampons : PaAppMapStampListBtn_00 (Nt_StampIconLeaf_00^s + Sh, 48x48, BC4).
Les textures Leaf ne servent a rien d'autre (les icones epee/arc/bouclier/marmite sont celles du menu pause).

Couleur : le materiau des tampons colore la texture par interpolation noir -> blanc, noir (30,20,0) et
blanc (236,236,29) : le canal bleu ne peut pas depasser 29, l'orange est possible, le cyan non.
Les textures du jeu n'ont pas de couleur (BC4 = alpha seul, R8G8 = gris + alpha). Pour garder la meme
taille d'octets (rien ne bouge dans le BNTX) :
  - atlas : R8G8 -> R5G6B5 (format deja utilise par le jeu, 0x0701, 2 octets/pixel, meme rangement),
    selecteur de composantes r=R g=G b=G a=B : l'alpha est range dans le canal bleu (5 bits), les
    8 autres tampons restent gris (quantifies a 5/6 bits) ;
  - 48x48 et 72x72 : BC4 -> BC1 (deja utilise par le jeu, 0x1a01, 8 octets par bloc 4x4), alpha 1 bit ;
  - ombres : restent en BC4, forme de l'ombre de la fleche.
Avec --mono, les formats ne changent pas : fleche jaune comme celle de Link (repli si la couleur
s'affiche mal en jeu).

Taille : les deux .bflyt grandissent ; dans l'archive, les fichiers qui suivent (dont le BNTX, aligne sur
0x1000) sont decales d'un multiple de 0x1000, dans Bootup.pack d'un multiple de 0x2000 (alignements gardes,
verifies). Layout/Common.blarc grandit d'autant dans la table des tailles (RSTB).

Entrees : <romfs>/Pack/Bootup.pack ; table des tailles : <sortie>/System/Resource/...srsizetable si elle
existe (ecrite par build_puppet.py), sinon celle de <romfs>.
Sortie  : <sortie>/Pack/Bootup.pack et la table des tailles (ecrits a la fin ; en cas d'erreur rien n'est
ecrit : le jeu garde la feuille d'origine et le plugin ne trouve pas ses tekstvakken, il ne montre rien).

Usage : python -I tools/build_coop_layout.py <romfs> <sortie> [--mono] [--no-icon] [--no-text] [--preview <dossier>]
Dependances : oead, rstb (PyPI).
"""
import argparse
import os
import math
import struct
import sys
import zlib

import oead
import rstb
import rstb.util

LAYOUT = "Layout/Common.sblarc"
BNTX = "timg/__Combined.bntx"
RSTB_NAME = "Layout/Common.blarc"
ARROW, ARROW_SH = "Nt_MapPlayerIconNew_00^s", "Nt_MapPlayerIconNewSh_00^s"
ATLAS, ATLAS_CELL, ATLAS_CELLS = "Nt_MapStampIconMarge_00^f", 7, 9  # case 7 = feuille (icone 34)
DOT_CELL = 8  # case 8 = gemme (icone 35) : punt van de partner aan de rand van de minimap (map_marker.cpp)
SLOTS = [("Nt_StampIconLeaf_00^s", "Nt_StampIconLeafSh_00^s"), ("Nt_StampIconLeafL_00^s", "Nt_StampIconLeafShL_00^s")]
# Orange vif apres le materiau : (30 + 1.0*206, 20 + 0.38*216, 0) = (236, 102, 0) ; Link est (245,245,6).
COLOR = (1.0, 0.62, 0.0)

FMT_R8G8, FMT_R5G6B5, FMT_BC1, FMT_BC4 = 0x0901, 0x0701, 0x1A01, 0x1D01
CS_GREY_ALPHA, CS_ONE_ALPHA, CS_RGBA = 0x03020202, 0x02010101, 0x05040302
CS_565_ALPHA_IN_B = 0x04030302  # r=R g=G b=G a=B (0 zero, 1 un, 2 R, 3 G, 4 B, 5 A)


# ---- BNTX (Switch) : lecture des textures, rangement « block linear » du Tegra X1 ----

def textures(b):
    if b[:4] != b"BNTX" or b[0x20:0x24] != b"NX  ":
        raise SystemExit("BNTX inattendu")
    count, = struct.unpack_from("<I", b, 0x24)
    table, = struct.unpack_from("<Q", b, 0x28)
    out = {}
    for i in range(count):
        info, = struct.unpack_from("<Q", b, table + 8 * i)
        if b[info:info + 4] != b"BRTI":
            raise SystemExit("BRTI attendu")
        mips, = struct.unpack_from("<H", b, info + 0x16)
        fmt, = struct.unpack_from("<I", b, info + 0x1C)
        w, h, depth, layers, layout = struct.unpack_from("<IIIII", b, info + 0x24)
        size, = struct.unpack_from("<I", b, info + 0x50)
        cs, = struct.unpack_from("<I", b, info + 0x58)
        name_at, = struct.unpack_from("<Q", b, info + 0x60)
        ptrs, = struct.unpack_from("<Q", b, info + 0x70)
        data, = struct.unpack_from("<Q", b, ptrs)
        n, = struct.unpack_from("<H", b, name_at)
        name = b[name_at + 2:name_at + 2 + n].decode()
        out[name] = dict(info=info, fmt=fmt, w=w, h=h, mips=mips, depth=depth, layers=layers,
                         bh=1 << (layout & 7), size=size, cs=cs, data=data)
    return out


def gob_addr(x, y, width, bpp, bh):
    """Adresse d'un element (pixel ou bloc) dans une image block linear (AboodXD, swizzle.py)."""
    gobs_wide = (width * bpp + 63) // 64
    a = (y // (8 * bh)) * 512 * bh * gobs_wide + (x * bpp // 64) * 512 * bh + (y % (8 * bh) // 8) * 512
    x *= bpp
    return a + ((x % 64) // 32) * 256 + ((y % 8) // 2) * 64 + ((x % 32) // 16) * 32 + (y % 2) * 16 + (x % 16)


def check_simple(t, name):
    if t["mips"] != 1 or t["depth"] != 1 or t["layers"] != 1:
        raise SystemExit(f"{name} : texture inattendue (mips/profondeur/couches)")


# ---- Decodage (pour lire la fleche et verifier le resultat) ; pixels en flottants 0..1, RGBA ----

def bc4_palette(r0, r1):
    if r0 > r1:
        return [r0, r1] + [((6 - i) * r0 + (i + 1) * r1) // 7 for i in range(6)]
    return [r0, r1] + [((4 - i) * r0 + (i + 1) * r1) // 5 for i in range(4)] + [0, 255]


def rgb565(c):
    return ((c & 31) * 255 // 31, ((c >> 5) & 63) * 255 // 63, (c >> 11) * 255 // 31)


def bc1_colors(c0, c1):
    a, b = rgb565(c0), rgb565(c1)
    if c0 > c1:
        return [a + (255,), b + (255,), tuple((2 * x + y) // 3 for x, y in zip(a, b)) + (255,),
                tuple((x + 2 * y) // 3 for x, y in zip(a, b)) + (255,)]
    return [a + (255,), b + (255,), tuple((x + y) // 2 for x, y in zip(a, b)) + (255,), (0, 0, 0, 0)]


def apply_cs(raw, cs):
    """raw = (R, G, B, A) de la texture en 0..255 ; rend la couleur vue par le shader."""
    src = (0, 255) + tuple(raw)
    return tuple(src[(cs >> (8 * k)) & 0xFF] for k in range(4))


def decode(b, t):
    w, h, base, fmt = t["w"], t["h"], t["data"], t["fmt"]
    px = [[(0, 0, 0, 0)] * w for _ in range(h)]
    if fmt in (FMT_BC4, FMT_BC1):
        bw = (w + 3) // 4
        for by in range((h + 3) // 4):
            for bx in range(bw):
                a = base + gob_addr(bx, by, bw, 8, t["bh"])
                blk = b[a:a + 8]
                if fmt == FMT_BC4:
                    pal = bc4_palette(blk[0], blk[1])
                    bits = int.from_bytes(blk[2:8], "little")
                    vals = [(pal[(bits >> (3 * i)) & 7], 0, 0, 255) for i in range(16)]
                else:
                    c0, c1, bits = struct.unpack("<HHI", blk)
                    pal = bc1_colors(c0, c1)
                    vals = [pal[(bits >> (2 * i)) & 3] for i in range(16)]
                for i in range(16):
                    x, y = bx * 4 + i % 4, by * 4 + i // 4
                    if x < w and y < h:
                        px[y][x] = apply_cs(vals[i], t["cs"])
    elif fmt in (FMT_R8G8, FMT_R5G6B5):
        for y in range(h):
            for x in range(w):
                a = base + gob_addr(x, y, w, 2, t["bh"])
                if fmt == FMT_R8G8:
                    raw = (b[a], b[a + 1], 0, 255)
                else:
                    raw = rgb565(b[a] | b[a + 1] << 8) + (255,)
                px[y][x] = apply_cs(raw, t["cs"])
    else:
        raise SystemExit(f"format {fmt:#x} non gere")
    return [[tuple(v / 255 for v in p) for p in row] for row in px]


# ---- Encodage ----

def q(v, bits):
    m = (1 << bits) - 1
    return max(0, min(m, int(v * m + 0.5)))


def to565(c):
    return q(c[0], 5) | q(c[1], 6) << 5 | q(c[2], 5) << 11


def encode_bc4_block(vals):
    lo, hi = min(vals), max(vals)
    r0, r1 = q(hi, 8), q(lo, 8)
    if r0 == r1:
        return bytes([r0, r1]) + bytes(6)
    pal = bc4_palette(r0, r1)
    bits = 0
    for i, v in enumerate(vals):
        k = min(range(8), key=lambda j: abs(pal[j] - v * 255))
        bits |= k << (3 * i)
    return bytes([r0, r1]) + bits.to_bytes(6, "little")


def encode_bc1_block(pixels):
    """pixels : 16 x (r, g, b, a). Alpha 1 bit (seuil 0,5), mode 3 couleurs + transparent si besoin."""
    opaque = [p for p in pixels if p[3] >= 0.5]
    holes = len(opaque) < 16
    if not opaque:
        return struct.pack("<HHI", 0, 0, 0xFFFFFFFF)
    lum = lambda p: 0.3 * p[0] + 0.59 * p[1] + 0.11 * p[2]
    hi, lo = max(opaque, key=lum), min(opaque, key=lum)
    c_hi, c_lo = to565(hi), to565(lo)
    if holes or c_hi == c_lo:
        c0, c1 = min(c_hi, c_lo), max(c_hi, c_lo)  # c0 <= c1 : 3 couleurs + transparent
    else:
        c0, c1 = max(c_hi, c_lo), min(c_hi, c_lo)  # c0 > c1 : 4 couleurs
    pal = bc1_colors(c0, c1)
    choices = [0, 1, 2] if c0 <= c1 else [0, 1, 2, 3]
    bits = 0
    for i, p in enumerate(pixels):
        if p[3] < 0.5:
            k = 3
        else:
            k = min(choices, key=lambda j: sum((pal[j][c] / 255 - p[c]) ** 2 for c in range(3)))
        bits |= k << (2 * i)
    return struct.pack("<HHI", c0, c1, bits)


def write_blocks(b, t, img, encoder):
    w, h = t["w"], t["h"]
    bw = (w + 3) // 4
    for by in range((h + 3) // 4):
        for bx in range(bw):
            blk = [img[min(by * 4 + i // 4, h - 1)][min(bx * 4 + i % 4, w - 1)] for i in range(16)]
            a = t["data"] + gob_addr(bx, by, bw, 8, t["bh"])
            b[a:a + 8] = encoder(blk)


# ---- Image : fleche + ombre, recadree et mise a l'echelle ----

def sample(img, x, y):
    """Bilineaire, hors image = transparent."""
    h, w = len(img), len(img[0])
    x0, y0 = int(x // 1), int(y // 1)
    fx, fy = x - x0, y - y0
    acc = [0.0] * 4
    for dy, wy in ((0, 1 - fy), (1, fy)):
        for dx, wx in ((0, 1 - fx), (1, fx)):
            xx, yy = x0 + dx, y0 + dy
            if 0 <= xx < w and 0 <= yy < h and wx * wy > 0:
                p = img[yy][xx]
                for c in range(4):
                    acc[c] += p[c] * wx * wy
    return tuple(acc)


def bbox(alpha_imgs, thr=0.03):
    xs, ys = [], []
    for img in alpha_imgs:
        for y, row in enumerate(img):
            for x, p in enumerate(row):
                if p[3] > thr:
                    xs.append(x)
                    ys.append(y)
    if not xs:
        raise SystemExit("image vide")
    return min(xs), min(ys), max(xs) + 1, max(ys) + 1


def fit(src, src_box, size, dst_box, ss=4):
    """Recopie src_box de src dans dst_box (meme rapport, centre) d'une image size x size ; sur-echantillonne."""
    sx0, sy0, sx1, sy1 = src_box
    dx0, dy0, dx1, dy1 = dst_box
    scale = min((dx1 - dx0) / (sx1 - sx0), (dy1 - dy0) / (sy1 - sy0))
    ox = (dx0 + dx1) / 2 - (sx0 + sx1) / 2 * scale
    oy = (dy0 + dy1) / 2 - (sy0 + sy1) / 2 * scale
    out = []
    for y in range(size[1]):
        row = []
        for x in range(size[0]):
            acc = [0.0] * 4
            for j in range(ss):
                for i in range(ss):
                    u = (x + (i + 0.5) / ss - ox) / scale - 0.5
                    v = (y + (j + 0.5) / ss - oy) / scale - 0.5
                    p = sample(src, u, v)
                    for c in range(4):
                        acc[c] += p[c]
            row.append(tuple(a / (ss * ss) for a in acc))
        out.append(row)
    return out


def alpha_only(img):
    """Texture BC4 du jeu decodee (1,1,1,a) -> masque."""
    return [[(1.0, 1.0, 1.0, p[3]) for p in row] for row in img]


def colorize(mask, color):
    return [[(color[0], color[1], color[2], p[3]) for p in row] for row in mask]


def over(top, bottom):
    """Composition « top » sur « bottom » (couleurs non premultipliees)."""
    out = []
    for rt, rb in zip(top, bottom):
        row = []
        for t, b in zip(rt, rb):
            a = t[3] + b[3] * (1 - t[3])
            if a <= 0:
                row.append((0.0, 0.0, 0.0, 0.0))
                continue
            row.append(tuple((t[c] * t[3] + b[c] * b[3] * (1 - t[3])) / a for c in range(3)) + (a,))
        out.append(row)
    return out


def png(path, img, background=(0.24, 0.24, 0.24)):
    h, w = len(img), len(img[0])
    raw = bytearray()
    for row in img:
        raw.append(0)
        for p in row:
            raw += bytes(int(255 * (p[c] * p[3] + background[c] * (1 - p[3])) + 0.5) for c in range(3))
    chunk = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(bytes(raw))) + chunk(b"IEND", b""))


def through_material(img, black=(30, 20, 0), white=(236, 236, 29)):
    """Couleur a l'ecran : interpolation noir -> blanc du materiau des tampons."""
    return [[tuple((black[c] + p[c] * (white[c] - black[c])) / 255 for c in range(3)) + (p[3],) for p in row]
            for row in img]


def scale_up(img, k):
    return [[p for p in row for _ in range(k)] for row in img for _ in range(k)]


# ---- Construction ----

def build(bntx, mono):
    b = bytearray(bntx)
    T = textures(b)
    for n in [ARROW, ARROW_SH, ATLAS] + [s for pair in SLOTS for s in pair]:
        if n not in T:
            raise SystemExit(f"texture absente : {n}")
        check_simple(T[n], n)
    for n in [ARROW, ARROW_SH] + [s for pair in SLOTS for s in pair]:
        if T[n]["fmt"] != FMT_BC4 or T[n]["cs"] != CS_ONE_ALPHA:
            raise SystemExit(f"{n} : format {T[n]['fmt']:#x} inattendu")
    at = T[ATLAS]
    if at["fmt"] != FMT_R8G8 or at["cs"] != CS_GREY_ALPHA or (at["w"], at["h"]) != (32 * ATLAS_CELLS, 32):
        raise SystemExit(f"{ATLAS} : format inattendu")

    arrow = alpha_only(decode(b, T[ARROW]))
    shadow = [[(0.0, 0.0, 0.0, p[3]) for p in row] for row in decode(b, T[ARROW_SH])]
    # Cadrage sur la fleche seule (l'ombre floue deborde) ; marge pour l'ombre autour.
    ax0, ay0, ax1, ay1 = bbox([arrow], thr=0.5)
    m = max(ax1 - ax0, ay1 - ay0) * 0.12
    src_box = (ax0 - m, ay0 - m, ax1 + m, ay1 + m)
    color = (1.0, 1.0, 1.0) if mono else COLOR
    expect = {}

    # 48x48 et 72x72 : fleche (couleur) et ombre, placees comme la feuille d'origine.
    for main, sh in SLOTS:
        tm, ts = T[main], T[sh]
        size = (tm["w"], tm["h"])
        dst_box = bbox([decode(b, tm), decode(b, ts)])
        fg = fit(colorize(arrow, color), src_box, size, dst_box)
        bg = fit(shadow, src_box, size, dst_box)
        write_blocks(b, ts, [[(p[3], 0, 0, 1) for p in row] for row in bg], lambda blk: encode_bc4_block([p[0] for p in blk]))
        if mono:
            write_blocks(b, tm, [[(p[3], 0, 0, 1) for p in row] for row in fg], lambda blk: encode_bc4_block([p[0] for p in blk]))
        else:
            struct.pack_into("<I", b, tm["info"] + 0x1C, FMT_BC1)
            struct.pack_into("<I", b, tm["info"] + 0x58, CS_RGBA)
            tm["fmt"], tm["cs"] = FMT_BC1, CS_RGBA
            write_blocks(b, tm, fg, encode_bc1_block)
        expect[main], expect[sh] = fg, bg

    # Atlas : case 7 = fleche sur son ombre ; les autres cases gardent leur image.
    atlas = decode(b, at)
    x0 = ATLAS_CELL * 32
    # Hele cel gebruiken (1 px rand) : de pijl was op de minimap te klein om goed te zien (20-12-2026).
    # Zo groot als de pijl van Link op de minimap (20-12-2026 : met de hele cel was hij anderhalf keer zo groot).
    dst_box = (7, 7, 25, 25)
    # Geen schaduw of donkere rand meer (speltest 20-12-2026 : « dikke zwarte rand die er niet omheen hoeft »).
    cell = fit(colorize(arrow, color), src_box, (32, 32), dst_box)
    for y in range(32):
        atlas[y][x0:x0 + 32] = cell[y]
    # Case 8 : rond oranje punt zonder rand (partner buiten de minimap), gladde randen (4x4 monsters).
    d0 = DOT_CELL * 32
    for y in range(32):
        for x in range(32):
            fill = edge = 0
            for sy in range(4):
                for sx in range(4):
                    r = math.hypot(x + (sx + 0.5) / 4 - 16, y + (sy + 0.5) / 4 - 16)
                    fill += r <= 6.5
            fa = fill / 16
            c = color if not mono else (1.0, 1.0, 1.0)
            # Alleen de punt, zonder donkere ring (speltest 20-12-2026).
            atlas[y][d0 + x] = (c[0], c[1], c[2], fa)
    if not mono:
        struct.pack_into("<I", b, at["info"] + 0x1C, FMT_R5G6B5)
        struct.pack_into("<I", b, at["info"] + 0x58, CS_565_ALPHA_IN_B)
        at["fmt"], at["cs"] = FMT_R5G6B5, CS_565_ALPHA_IN_B
    for y in range(32):
        for x in range(32 * ATLAS_CELLS):
            p = atlas[y][x]
            a = at["data"] + gob_addr(x, y, at["w"], 2, at["bh"])
            if mono:
                b[a], b[a + 1] = q(p[0], 8), q(p[3], 8)
            else:
                # r=R, g=G (gris des autres tampons : R = G = gris), alpha dans B.
                struct.pack_into("<H", b, a, q(p[0], 5) | q(p[1], 6) << 5 | q(p[3], 5) << 11)
    if not mono:  # b = G dans le selecteur : le bleu vu vaut le vert (le materiau le borne a 29/255)
        atlas = [[(p[0], p[1], p[1], p[3]) for p in row] for row in atlas]
    expect[ATLAS] = atlas
    return bytes(b), expect


def verify(old, new, expect, mono):
    """Relit le BNTX ecrit : memes octets hors des textures touchees, images decodees proches de l'attendu."""
    if len(old) != len(new):
        raise SystemExit("taille du BNTX changee")
    T0, T1 = textures(old), textures(new)
    touched = []
    for n in expect:
        t = T1[n]
        touched.append((t["data"], t["data"] + t["size"]))
        touched.append((t["info"] + 0x1C, t["info"] + 0x20))
        touched.append((t["info"] + 0x58, t["info"] + 0x5C))
    # Comparaison par tranches : tout ce qui est hors des zones touchees doit etre identique.
    pos = 0
    for a, z in sorted(touched):
        if old[pos:a] != new[pos:a]:
            raise SystemExit("octets changes hors des textures du tampon")
        pos = max(pos, z)
    if old[pos:] != new[pos:]:
        raise SystemExit("octets changes hors des textures du tampon")
    worst = {}
    for n, img in expect.items():
        got = decode(new, T1[n])
        err = 0.0
        for rg, re in zip(got, img):
            for pg, pe in zip(rg, re):
                if n == ATLAS or not n.endswith("Sh_00^s") and not n.endswith("ShL_00^s"):
                    if pe[3] >= 0.5 and pg[3] >= 0.5:
                        err = max(err, max(abs(pg[c] - pe[c]) for c in range(3)))
                if T1[n]["fmt"] == FMT_BC1:
                    if (pe[3] >= 0.5) != (pg[3] >= 0.5):
                        err = max(err, 1.0)
                else:
                    err = max(err, abs(pg[3] - pe[3]))
        worst[n] = err
        if err > 0.2:
            raise SystemExit(f"{n} : image relue trop differente ({err:.2f})")
    # Les 8 autres cases de l'atlas : comme avant, a la quantification pres.
    a0, a1 = decode(old, T0[ATLAS]), decode(new, T1[ATLAS])
    e = 0.0
    for y in range(32):
        for x in range(32 * ATLAS_CELLS):
            if x // 32 not in (ATLAS_CELL, DOT_CELL):
                p0, p1 = a0[y][x], a1[y][x]
                e = max(e, abs(p0[3] - p1[3]), *(abs(p0[c] - p1[c]) for c in range(3) if p0[3] > 0.05))
    if e > (0.01 if mono else 0.04):
        raise SystemExit(f"autres tampons de l'atlas abimes ({e:.3f})")
    worst["autres cases de l'atlas"] = e
    return worst


# ---- Layouts (BFLYT version 8, petit-boutiste) : nouveaux tekstvakken ----

# Champs d'un panneau (pan1, txt1...) : nom 0x0C (24 octets), position 0x2C (3 flottants), taille 0x4C.
# txt1 apres le panneau : 0x54 octets du tampon, 0x56 octets de la chaine, 0x58 materiau, 0x5A police,
# 0x5C position du texte (bits 0-1 : 0 centre, 1 gauche, 2 droite), 0x64 decalage de la chaine,
# 0x70 taille de police (2 flottants), 0x80 decalage du tekst-ID. Octet 0x09 : origine du panneau (memes bits).
PANE_KINDS = (b"pan1", b"pic1", b"txt1", b"wnd1", b"prt1", b"bnd1", b"scr1", b"ali1")

# Afstand onder de minimap. Letter 24 x 30 (eigen maat van NormalS_00) in een paneel van 2/3 : 1 op 1 op 1080p, 16 x 20
# op 720p. Het spel rondt de halve tekstbreedte af in eenheden van het paneel : zo begint de tekst op 1080p op een hele
# pixel. Materiaal van de plaatsnamen op de kaart (donkere rand), met witte letters en een zwarte rand.
MINIMAP_TEXT = dict(
    src="T_Time_01", src_file="blyt/PaTime_00.bflyt", new="T_CoopDist_00", size=(240.0, 36.0), scale=(2 / 3, 2 / 3),
    font=(24.0, 30.0), chars=24, text_id="@T_CDst_00", left=False,
    mat=("blyt/PaMapLocationName_00.bflyt", "T_Name_00", (0, 0, 0, 255), (255, 255, 255, 255)))

# Kleur per speler, zoals in plugin/overlay/source/program/players.hpp (Colors) ; tools/test_player_colors.py vergelijkt ze.
PLAYER_COLORS = {1: (0x4a, 0x9e, 0xff, 255), 2: (0xff, 0x4a, 0x42, 255), 3: (0x4a, 0xd7, 0x60, 255), 4: (0xff, 0xd9, 0x2e, 255)}

TEXTS = [
    # Pauzemenu : onderaan links, naast de knoppen van het spel (Pa_Guide_* staan rechts, x > -110).
    dict(file="blyt/PauseMenuInfo_00.bflyt", src="T_Rupee_00", new="T_CoopPartner_00", parent="N_TitleBarDown_00",
         pos=(-600.0, -318.0), size=(480.0, 27.0), font=(18.0, 22.0), chars=64, text_id="@T_CoopP_00", left=True),
    # Onder de minimap, gecentreerd. Niet meer in PaTime_00 (de klok) : die toont het spel pas na FindDungeon_Activated,
    # en MainScreen_00 schaalt hem met 0,85 (tekst wazig en links van het midden). De animatie « MiniMap » zet N_Cut_01
    # (met de icoontjes) op (510, -240), uitsnede 210 x 328. N_MiniMapLine_00 is alleen als minimap zichtbaar, maar zijn
    # noordpijl is op geen schermbeeld te zien : daar hangt de tekst dus niet aan.
    dict(MINIMAP_TEXT, file="blyt/AppMap_00.bflyt", parent="N_Cut_01", pos=(0.0, -96.0)),
    # Titanen, kasteel van Hyrule en laatste proef : daar is de minimap het 3D-model rond (410, -216), 512 x 288. Eronder
    # is geen ruimte, dus onderin dat vak ; N_MiniMapPos_00 schuift per Titaan mee.
    dict(MINIMAP_TEXT, file="blyt/AppMapDungeon_00.bflyt", parent="N_MiniMapPos_00", pos=(410.0, -336.0)),
    # Naam van de partner boven zijn levensbalk, vlak boven de getallen (T_HP_00 : midden op 11, 18 hoog). Zelfde ouder als de
    # balk, dus zelfde plek, grootte en in- en uitvliegen. Bij vijanden blijft het vak leeg (partner_ui.cpp, UpdateNames).
    dict(MINIMAP_TEXT, file="blyt/PaEnemyGauge_00.bflyt", new="T_CoopName_00", parent="N_Gauge_00", pos=(0.0, 28.0),
         text_id="@T_CNam_00"),
    # Nummer van die speler in zijn kleur, links van de balk. Een vak per nummer, elk met zijn eigen kleur : de mod vult er een.
    *(dict(MINIMAP_TEXT, file="blyt/PaEnemyGauge_00.bflyt", new=f"T_CoopNr{n}_00", parent="N_Gauge_00", pos=(-58.0, 5.0), left=True,
           size=(48.0, 36.0), chars=4, text_id=f"@T_CNr{n}_00", mat=(*MINIMAP_TEXT["mat"][:3], color))
      for n, color in PLAYER_COLORS.items()),
    # Wie er meespelen, helemaal onderaan links : "P1: naam" in zijn kleur. Onder de plaatsnaam (y -276), de knoppenhulp en het
    # teken van de meesterstand (y -318) ; hetzelfde scherm als de levensbalken en de uithoudingsmeter.
    *(dict(MINIMAP_TEXT, file="blyt/MainScreen3D_00.bflyt", new=f"T_CoopPl{n}_00", parent="RootPane", pos=(-608.0 + 112.0 * (n - 1), -345.0),
           left=True, size=(200.0, 36.0), scale=(0.55, 0.55), text_id=f"@T_CPl{n}_00", mat=(*MINIMAP_TEXT["mat"][:3], color))
      for n, color in PLAYER_COLORS.items()),
    # Uitslag van een minigame, midden in beeld : titel, vier regels en wat je daarna kunt doen (partner_ui.cpp, UpdateResult).
    *(dict(MINIMAP_TEXT, file="blyt/MainScreen3D_00.bflyt", new=f"T_CoopMg{n}_00", parent="RootPane", pos=(0.0, y),
           size=(960.0, 36.0), scale=(k, k), chars=40, text_id=f"@T_CMg{n}_00")
      for n, y, k in ((0, 190.0, 1.2), (1, 140.0, 0.9), (2, 106.0, 0.9), (3, 72.0, 0.9), (4, 38.0, 0.9), (5, -6.0, 0.6))),
]


def sections(b):
    if b[:4] != b"FLYT" or b[4:6] != b"\xff\xfe":
        raise SystemExit("BFLYT petit-boutiste attendu")
    version, = struct.unpack_from("<I", b, 8)
    if version >> 24 != 8:
        raise SystemExit(f"BFLYT version {version:#x} inattendue (8.x attendu)")
    hs, = struct.unpack_from("<H", b, 6)
    ns, = struct.unpack_from("<H", b, 0x10)
    out, o = [], hs
    for _ in range(ns):
        size, = struct.unpack_from("<I", b, o + 4)
        out.append(bytes(b[o:o + size]))
        o += size
    if o != len(b) or struct.unpack_from("<I", b, 0xC)[0] != len(b):
        raise SystemExit("BFLYT : tailles des sections incoherentes")
    return bytes(b[:hs]), out


def pane_name(s):
    return s[12:36].split(b"\0")[0].decode("ascii", "replace")


def find_pane(secs, name, kinds=PANE_KINDS):
    hits = [i for i, s in enumerate(secs) if s[:4] in kinds and pane_name(s) == name]
    if len(hits) != 1:
        raise SystemExit(f"panneau {name} : {len(hits)} trouve(s)")
    return hits[0]


def materials(mat):
    n, = struct.unpack_from("<H", mat, 8)
    offs = list(struct.unpack_from(f"<{n}I", mat, 12))
    return n, offs


def text_id(t):
    tid, = struct.unpack_from("<I", t, 0x80)
    return t[tid:t.index(b"\0", tid)].decode("ascii") if tid else ""


def left_edge(x, width, origin):
    h = origin & 3
    return x - width / 2 if h == 0 else x if h == 1 else x - width


def material_of(secs, box):
    """Bytes van het materiaal van tekstvak `box`."""
    mat = next(s for s in secs if s[:4] == b"mat1")
    mi, = struct.unpack_from("<H", secs[find_pane(secs, box, (b"txt1",))], 0x58)
    n, offs = materials(mat)
    if mi >= n:
        raise SystemExit(f"{box} : materiau {mi} hors limites")
    return mat[offs[mi]:offs[mi + 1] if mi + 1 < n else len(mat)]


def font_names(secs):
    """Lettertypen van het bestand (fnl1), in volgorde."""
    fnl = next((s for s in secs if s[:4] == b"fnl1"), None)
    if fnl is None:
        return []
    n, offs = materials(fnl)  # zelfde kop als mat1, maar de plaatsen tellen vanaf 12
    return [fnl[12 + o:fnl.index(b"\0", 12 + o)].decode("ascii") for o in offs]


def font_index(secs, name):
    """Nummer van dit lettertype in secs ; staat het er niet bij, dan komt het achteraan (de andere houden hun nummer)."""
    names = font_names(secs)
    if name in names:
        return names.index(name)
    names.append(name)
    offs, blob = [], b""
    for x in names:
        offs.append(4 * len(names) + len(blob))
        blob += x.encode() + b"\0"
    body = struct.pack(f"<HH{len(names)}I", len(names), 0, *offs) + blob
    body += b"\0" * (-len(body) % 4)
    fnl = b"fnl1" + struct.pack("<I", 8 + len(body)) + body
    if len(names) > 1:
        secs[next(i for i, s in enumerate(secs) if s[:4] == b"fnl1")] = fnl
    else:
        secs.insert(next(i for i, s in enumerate(secs) if s[:4] == b"mat1"), fnl)
    return len(names) - 1


def add_textbox(b, src, new, parent, size, chars, text_id, left, pos=None, below=None, font=None, scale=None,
                donor=None, material=None):
    """
    Copie le tekstvak src sous un nouveau nom, avec un materiau a lui, et le met en dernier enfant de parent.
    donor : ander .bflyt waar src in staat (het lettertype komt zo nodig in de lijst van b).
    material : bytes van een ander materiaal dan dat van src.
    """
    hdr, secs = sections(b)
    dsecs = sections(donor)[1] if donor else secs
    if any(s[:4] in PANE_KINDS and pane_name(s) == new for s in secs):
        raise SystemExit(f"{new} existe deja (Bootup.pack deja modifie ?)")
    tsrc = dsecs[find_pane(dsecs, src, (b"txt1",))]
    font_name = font_names(dsecs)[struct.unpack_from("<H", tsrc, 0x5A)[0]]
    font_no = font_index(secs, font_name)
    mi_sec = next(i for i, s in enumerate(secs) if s[:4] == b"mat1")
    mat = secs[mi_sec]
    n, offs = materials(mat)
    m = bytearray(material or material_of(dsecs, src))
    if len(new) > 27:
        raise SystemExit(f"{new} : nom trop long pour un materiau")
    m[0:28] = new.encode().ljust(28, b"\0")
    body = mat[12 + 4 * n:]
    new_offs = [x + 4 for x in offs] + [12 + 4 * (n + 1) + len(body)]
    new_mat = bytearray(mat[:8]) + struct.pack("<HH", n + 1, 0) + struct.pack(f"<{n + 1}I", *new_offs) + body + m
    struct.pack_into("<I", new_mat, 4, len(new_mat))

    t = bytearray(tsrc)
    if len(new) > 23:
        raise SystemExit(f"{new} : nom trop long")
    t[12:36] = new.encode().ljust(24, b"\0")
    sx, sy, _ = struct.unpack_from("<fff", t, 0x2C)
    sw, _ = struct.unpack_from("<ff", t, 0x4C)
    origin = t[9]
    if left:
        t[9] = (origin & ~3) | 1
        t[0x5C] = (t[0x5C] & ~3) | 1
    else:
        t[0x5C] &= ~3  # gecentreerd (T_Time_01 zelf is links uitgelijnd)
    if pos is None:  # meme bord gauche que la source, `below` plus bas
        x = left_edge(sx, sw, origin)
        x = x if t[9] & 3 == 1 else x + size[0] / 2 if t[9] & 3 == 0 else x + size[0]
        pos = (x, sy - below)
    struct.pack_into("<fff", t, 0x2C, pos[0], pos[1], 0.0)
    struct.pack_into("<ff", t, 0x4C, size[0], size[1])
    if scale is not None:
        struct.pack_into("<ff", t, 0x44, scale[0], scale[1])
    if font is not None:
        struct.pack_into("<ff", t, 0x70, font[0], font[1])
    struct.pack_into("<HH", t, 0x54, 2 * chars, 2)  # tampon ; chaine initiale vide (juste le 0)
    struct.pack_into("<HH", t, 0x58, n, font_no)    # le nouveau materiau (dernier), la police
    toff, = struct.unpack_from("<I", t, 0x64)
    if toff:
        struct.pack_into("<H", t, toff, 0)
    tid, = struct.unpack_from("<I", t, 0x80)
    if not tid:
        raise SystemExit(f"{src} : pas de tekst-ID a remplacer")
    old = bytes(t[tid:t.index(b"\0", tid)])
    if len(text_id) > len(old) or not text_id.startswith("@"):
        raise SystemExit(f"tekst-ID {text_id} trop long (place pour {len(old)} : {old!r})")
    t[tid:tid + len(old)] = text_id.encode().ljust(len(old), b"\0")

    # Dernier enfant de parent : avant le pae1 qui ferme son pas1.
    i = find_pane(secs, parent, (b"pan1",))
    j = i + 1
    while secs[j][:4] == b"usd1":
        j += 1
    if secs[j][:4] != b"pas1":
        raise SystemExit(f"{parent} n'a pas d'enfants")
    depth = 0
    for k in range(j, len(secs)):
        if secs[k][:4] == b"pas1":
            depth += 1
        elif secs[k][:4] == b"pae1":
            depth -= 1
            if depth == 0:
                break
    else:
        raise SystemExit(f"{parent} : fin des enfants introuvable")
    out_secs = list(secs)
    out_secs[mi_sec] = bytes(new_mat)
    out_secs.insert(k, bytes(t))
    out = bytearray(hdr) + b"".join(out_secs)
    struct.pack_into("<I", out, 0xC, len(out))
    struct.pack_into("<H", out, 0x10, len(out_secs))
    return bytes(out), dict(pos=pos, material=n, material_bytes=bytes(m), font_name=font_name)


def tree(b):
    """(nom, type, parent, section) de chaque panneau, dans l'ordre du fichier."""
    _, secs = sections(b)
    stack, last, out = [], None, []
    for s in secs:
        kind = s[:4]
        if kind in PANE_KINDS:
            last = pane_name(s)
            out.append((last, kind, stack[-1] if stack else None, s))
        elif kind == b"pas1":
            stack.append(last)
        elif kind == b"pae1":
            stack.pop()
    return out


def verify_textbox(old, new, spec, info):
    """Relit le .bflyt : memes sections qu'avant (mat1 et fnl1 : seulement un ajout a la fin), le nouveau tekstvak au bon endroit."""
    _, s0 = sections(old)
    _, s1 = sections(new)
    added = [s for s in s1 if s[:4] == b"txt1" and pane_name(s) == spec["new"]]
    f0, f1 = font_names(s0), font_names(s1)
    s0, s1 = ([s for s in x if s[:4] != b"fnl1"] for x in (s0, s1))
    if len(added) != 1 or len(s1) != len(s0) + 1:
        raise SystemExit(f"{spec['file']} : nouveau tekstvak absent ou en double")
    if f1 not in (f0, f0 + [info["font_name"]]):
        raise SystemExit(f"{spec['file']} : lijst met lettertypen onjuist")
    rest = [s for s in s1 if s is not added[0]]
    for a, c in zip(s0, rest):
        if a[:4] == b"mat1":
            n0, _ = materials(a)
            n1, offs = materials(c)
            if n1 != n0 + 1 or c[offs[-1]:] != info["material_bytes"] or c[12 + 4 * n1:offs[-1]] != a[12 + 4 * n0:]:
                raise SystemExit(f"{spec['file']} : materiau ajoute incorrect")
        elif a != c:
            raise SystemExit(f"{spec['file']} : section {a[:4]!r} changee")
    panes = {name: (kind, parent) for name, kind, parent, _ in tree(new)}
    if panes.get(spec["new"]) != (b"txt1", spec["parent"]):
        raise SystemExit(f"{spec['file']} : {spec['new']} n'est pas sous {spec['parent']}")
    t = added[0]
    bufb, strb, mi, fi = struct.unpack_from("<HHHH", t, 0x54)
    if ((bufb, strb, mi) != (2 * spec["chars"], 2, info["material"]) or f1[fi] != info["font_name"]
            or text_id(t) != spec["text_id"]):
        raise SystemExit(f"{spec['file']} : champs de {spec['new']} incorrects")
    want = (*info["pos"], *spec.get("scale", struct.unpack_from("<ff", t, 0x44)), *spec["size"], *spec["font"])
    got = struct.unpack_from("<ff", t, 0x2C) + struct.unpack_from("<4f", t, 0x44) + struct.unpack_from("<ff", t, 0x70)
    if any(abs(a - c) > 1e-4 for a, c in zip(want, got)) or t[0x5C] & 3 != (1 if spec["left"] else 0):
        raise SystemExit(f"{spec['file']} : plek, maat of uitlijning van {spec['new']} onjuist")
    kinds = [s[:4] for s in sections(new)[1]]
    if kinds.index(b"fnl1") > kinds.index(b"mat1"):
        raise SystemExit(f"{spec['file']} : lijst met lettertypen staat achter de materialen")
    return dict(pos=struct.unpack_from("<ff", t, 0x2C), size=struct.unpack_from("<ff", t, 0x4C),
                origin=t[9], textpos=t[0x5C], font=struct.unpack_from("<ff", t, 0x70))


def build_texts(blarc_bytes):
    """Ajoute les tekstvakken ; renvoie la nouvelle archive et un resume par fichier."""
    out = blarc_bytes
    report = []
    for spec in TEXTS:
        arc = oead.Sarc(out)
        old = bytes(arc.get_file(spec["file"]).data)
        args = {k: v for k, v in spec.items() if k not in ("file", "src_file", "mat")}
        if "src_file" in spec:
            args["donor"] = bytes(arc.get_file(spec["src_file"]).data)
        if "mat" in spec:
            file, box, black, white = spec["mat"]
            m = bytearray(material_of(sections(bytes(arc.get_file(file).data))[1], box))
            m[36:44] = bytes(black + white)  # kleuren op dezelfde plek als in recolor_stamp_material
            args["material"] = bytes(m)
        new, info = add_textbox(old, **args)
        detail = verify_textbox(old, new, spec, info)
        out = replace_in_sarc(out, spec["file"], new, step=0x1000)
        report.append((spec, len(old), len(new), detail))
    return out, report


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("romfs")
    ap.add_argument("out")
    ap.add_argument("--mono", action="store_true", help="fleche jaune, formats du jeu inchanges")
    ap.add_argument("--no-icon", action="store_true", help="ne pas changer l'icone du partenaire sur la carte")
    ap.add_argument("--no-text", action="store_true", help="ne pas ajouter les tekstvakken du partenaire")
    ap.add_argument("--preview", help="dossier ou ecrire des PNG de controle")
    args = ap.parse_args()
    if args.no_icon and args.no_text:
        raise SystemExit("rien a faire (--no-icon et --no-text)")

    pack_path = os.path.join(args.romfs, "Pack", "Bootup.pack")
    pack_bytes = open(pack_path, "rb").read()
    pack = oead.Sarc(pack_bytes)
    comp = bytes(pack.get_file(LAYOUT).data)
    blarc_bytes = bytes(oead.yaz0.decompress(comp))
    blarc = oead.Sarc(blarc_bytes)
    bntx = bytes(blarc.get_file(BNTX).data)
    new_blarc = blarc_bytes
    changed = set()
    summary = []

    # 1. Icone : BNTX remplace sur place (meme taille).
    expect, worst, new_bntx = {}, {}, bntx
    if not args.no_icon:
        at = blarc_bytes.find(bntx)  # position des donnees dans l'archive
        if at < 0 or blarc_bytes.find(bntx, at + 1) >= 0:
            raise SystemExit("BNTX introuvable dans l'archive")
        # Textures altijd in de formaten van het spel (grijs + alfa) : de shader van de tampons kleurt alleen met
        # het grijs (R), een kleur in de texture kwam vaal geel uit (20-12-2026). De kleur komt uit het materiaal.
        new_bntx, expect = build(bntx, True)
        worst = verify(bntx, new_bntx, expect, True)
        new_blarc = blarc_bytes[:at] + new_bntx + blarc_bytes[at + len(bntx):]
        changed.add(BNTX)
        summary.append(f"icone : fleche {'jaune' if args.mono else 'orange'} ({len(expect)} textures, ecart max relu "
                       f"{max(worst.values()):.3f})")

    # 1b. Kleur : wit van het materiaal P_StampIcon_00 (PaMapIcon_00.bflyt, kaart en minimap) wordt oranje.
    if not args.no_icon and not args.mono:
        new_blarc = recolor_stamp_material(new_blarc, blarc)
        changed.add(STAMP_LAYOUT)
        summary.append(f"{STAMP_LAYOUT} : {STAMP_MATERIAL} wit -> {STAMP_WHITE} (ook de eigen tampons van de speler)")

    # 2. Tekstvakken du partenaire (les .bflyt grandissent, la suite de l'archive se decale de 0x1000 en 0x1000).
    if not args.no_text:
        new_blarc, report = build_texts(new_blarc)
        for spec, before, after, d in report:
            changed.add(spec["file"])
            summary.append(f"{spec['file']} : {spec['new']} ({spec['text_id']}, {spec['chars']} tekens) sous {spec['parent']} "
                           f"en ({d['pos'][0]:.0f}, {d['pos'][1]:.0f}), {d['size'][0]:.0f}x{d['size'][1]:.0f}, "
                           f"police {d['font'][0]:.0f}x{d['font'][1]:.0f}, {before} -> {after} octets")

    # Relecture de l'archive : seuls les fichiers voulus changent, le BNTX garde son alignement.
    check = oead.Sarc(new_blarc)
    old_names = {f.name: bytes(f.data) for f in blarc.get_files()}
    new_names = {f.name: bytes(f.data) for f in check.get_files()}
    if set(old_names) != set(new_names):
        raise SystemExit("liste des fichiers de Layout/Common.sblarc changee")
    for name, data in old_names.items():
        if (name not in changed) != (data == new_names[name]):
            raise SystemExit(f"{name} : {'change' if name not in changed else 'pas change'} dans l'archive de layout")
    if new_names[BNTX] != new_bntx:
        raise SystemExit("archive de layout incoherente (BNTX)")
    if new_blarc.find(new_bntx) % 0x1000:
        raise SystemExit("BNTX plus aligne sur 0x1000")
    check_alignment(blarc_bytes, new_blarc, 0x1000)

    header = oead.yaz0.get_header(comp)
    new_comp = bytes(oead.yaz0.compress(new_blarc, data_alignment=header.data_alignment))
    new_pack = replace_in_sarc(pack_bytes, LAYOUT, new_comp)

    # Relecture : seul Layout/Common.sblarc change, chaque fichier garde au moins l'alignement d'origine.
    reread = oead.Sarc(new_pack)
    old_files = {f.name: f for f in pack.get_files()}
    new_files = {f.name: f for f in reread.get_files()}
    if set(old_files) != set(new_files):
        raise SystemExit("liste des fichiers de Bootup.pack changee")
    for name, f in old_files.items():
        g = new_files[name]
        if name != LAYOUT and bytes(f.data) != bytes(g.data):
            raise SystemExit(f"{name} change dans Bootup.pack")
    if bytes(oead.yaz0.decompress(bytes(new_files[LAYOUT].data))) != new_blarc:
        raise SystemExit("Layout/Common.sblarc relu different")
    check_alignment(pack_bytes, new_pack, 0x2000)

    # Table des tailles : Layout/Common.blarc grandit de la taille ajoutee a l'archive decompressee. Valeur de
    # depart : celle du jeu (RomFS), pas celle deja dans <sortie> : relancer le script ne l'augmente pas deux fois.
    rstb_out = os.path.join(args.out, "System", "Resource", "ResourceSizeTable.product.srsizetable")
    rstb_game = os.path.join(args.romfs, "System", "Resource", "ResourceSizeTable.product.srsizetable")
    rstb_in = rstb_out if os.path.exists(rstb_out) else rstb_game
    table = rstb.util.read_rstb(rstb_in, be=False)
    game_table = table if rstb_in == rstb_game else rstb.util.read_rstb(rstb_game, be=False)
    if not table.is_in_table(RSTB_NAME) or not game_table.is_in_table(RSTB_NAME):
        raise SystemExit(f"{RSTB_NAME} absent de la table des tailles")
    rstb_size = game_table.get_size(RSTB_NAME)
    delta = len(new_blarc) - len(blarc_bytes)
    if delta < 0:
        raise SystemExit("archive de layout plus petite qu'avant : inattendu")
    write_table = delta != 0 or table.get_size(RSTB_NAME) != rstb_size
    if write_table:
        table.set_size(RSTB_NAME, rstb_size + delta)
        if table.get_size(RSTB_NAME) != rstb_size + delta:
            raise SystemExit("table des tailles : valeur relue differente")

    if args.preview and expect:
        os.makedirs(args.preview, exist_ok=True)
        T1 = textures(new_bntx)
        for n in expect:
            img = decode(new_bntx, T1[n])
            if n == ATLAS or "Sh" not in n:
                img = through_material(img)
            png(os.path.join(args.preview, n.replace("^", "_") + ".png"), scale_up(img, 4))

    # Ecriture a la fin. Une valeur trop grande dans la table des tailles est sans danger, une trop petite ferait
    # planter le jeu : la table est ecrite avant que le nouveau Bootup.pack prenne sa place.
    dest = os.path.join(args.out, "Pack", "Bootup.pack")
    os.makedirs(os.path.dirname(dest), exist_ok=True)
    tmp = dest + ".tmp"
    with open(tmp, "wb") as f:
        f.write(new_pack)
    if write_table:
        os.makedirs(os.path.dirname(rstb_out), exist_ok=True)
        rtmp = rstb_out[:-len(".srsizetable")] + ".tmp.srsizetable"  # extension .s* : write_rstb compresse en Yaz0
        rstb.util.write_rstb(table, rtmp, be=False)
        if rstb.util.read_rstb(rtmp, be=False).get_size(RSTB_NAME) != rstb_size + delta:
            raise SystemExit("table des tailles relue differente")
        os.replace(rtmp, rstb_out)
    os.replace(tmp, dest)
    for line in summary:
        print(line)
    print(f"{RSTB_NAME} : {rstb_size} -> {rstb_size + delta} octets dans la table des tailles (archive {len(blarc_bytes)} -> "
          f"{len(new_blarc)} octets) ; Bootup.pack {len(pack_bytes)} -> {len(new_pack)} octets -> {dest}")
    return 0


STAMP_LAYOUT, STAMP_MATERIAL = "blyt/PaMapIcon_00.bflyt", "P_StampIcon_00"
STAMP_WHITE = (255, 120, 0, 255)  # fel oranje ; Link is geel (245,245,6)
STAMP_WHITE_GAME = (236, 236, 29, 255)


def recolor_stamp_material(blarc_bytes, blarc):
    """Zet de witte kleur (interpolatie zwart -> wit) van het materiaal van de tampons op STAMP_WHITE, ter plaatse."""
    d = bytearray(bytes(blarc.get_file(STAMP_LAYOUT).data))
    if d[:4] != b"FLYT" or d[4:6] != b"\xff\xfe":
        raise SystemExit(f"{STAMP_LAYOUT} : FLYT little-endian verwacht")
    hs, = struct.unpack_from("<H", d, 6)
    n, = struct.unpack_from("<H", d, 0x10)
    p, hits = hs, []
    for _ in range(n):
        magic, size = d[p:p + 4], struct.unpack_from("<I", d, p + 4)[0]
        if magic == b"mat1":
            cnt, = struct.unpack_from("<H", d, p + 8)
            for o in struct.unpack_from(f"<{cnt}I", d, p + 12):
                m = p + o
                if d[m:m + 28].split(b"\0")[0].decode() == STAMP_MATERIAL:
                    hits.append(m)
        p += size
    if len(hits) != 1:
        raise SystemExit(f"{STAMP_MATERIAL} niet (of dubbel) gevonden")
    m = hits[0]
    if tuple(d[m + 36:m + 40]) != (30, 20, 0, 0) or tuple(d[m + 40:m + 44]) != STAMP_WHITE_GAME:
        raise SystemExit(f"{STAMP_MATERIAL} : onverwachte kleuren {d[m + 36:m + 44].hex()}")
    old = bytes(blarc.get_file(STAMP_LAYOUT).data)
    d[m + 40:m + 44] = bytes(STAMP_WHITE)
    at = blarc_bytes.find(old)
    if at < 0 or blarc_bytes.find(old, at + 1) >= 0:
        raise SystemExit(f"{STAMP_LAYOUT} niet eenduidig in het archief")
    return blarc_bytes[:at] + bytes(d) + blarc_bytes[at + len(old):]


def sarc_hash(name, key):
    h = 0
    for c in name.encode():
        h = (h * key + c) & 0xFFFFFFFF
    return h


def replace_in_sarc(p, name, data, step=0x2000):
    """
    Remplace un fichier d'un SARC (petit-boutiste) sans toucher au reste : les fichiers places avant
    gardent leurs octets et leur position, ceux d'apres sont decales d'un multiple de `step`, donc gardent
    leur alignement. (SarcWriter d'oead recalcule les alignements a sa facon : on evite.)
    """
    if p[:4] != b"SARC" or p[6:8] != b"\xff\xfe" or p[0x14:0x18] != b"SFAT":
        raise SystemExit("SARC petit-boutiste attendu")
    data_start, = struct.unpack_from("<I", p, 0xC)
    count, = struct.unpack_from("<H", p, 0x14 + 6)
    key, = struct.unpack_from("<I", p, 0x14 + 8)
    nodes = [list(struct.unpack_from("<IIII", p, 0x20 + 16 * i)) for i in range(count)]
    h = sarc_hash(name, key)
    hits = [n for n in nodes if n[0] == h]
    if len(hits) != 1:
        raise SystemExit(f"{name} introuvable (ou en double) dans le SARC")
    target = hits[0]
    start, end = target[2], target[3]
    later = [n[2] for n in nodes if n[2] > start]
    old_next = min(later) if later else end
    new_next = old_next
    while new_next < start + len(data):
        new_next += step
    delta = new_next - old_next
    out = bytearray(p[:data_start + start]) + data + bytes(new_next - start - len(data)) + p[data_start + old_next:]
    for i, n in enumerate(nodes):
        if n is target:
            n[3] = start + len(data)
        elif n[2] > start:
            n[2] += delta
            n[3] += delta
        struct.pack_into("<IIII", out, 0x20 + 16 * i, *n)
    struct.pack_into("<I", out, 0x8, len(out))
    return bytes(out)


def check_alignment(old, new, step):
    """Chaque fichier du nouveau SARC garde son decalage modulo `step` (alignement de l'original garde jusqu'a `step`)."""
    def offsets(p):
        data_start, = struct.unpack_from("<I", p, 0xC)
        sfat = 0x14
        n, = struct.unpack_from("<H", p, sfat + 6)
        out = {}
        for i in range(n):
            h, attr, start, end = struct.unpack_from("<IIII", p, sfat + 0xC + 16 * i)
            out[h] = data_start + start
        return out
    o, nw = offsets(old), offsets(new)
    if set(o) != set(nw):
        raise SystemExit("table des fichiers changee")
    for h, off in o.items():
        if (nw[h] - off) % step:
            raise SystemExit(f"alignement perdu pour un fichier ({h:#x} : {off:#x} -> {nw[h]:#x})")


if __name__ == "__main__":
    sys.exit(main())
