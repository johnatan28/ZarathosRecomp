"""gerar_fundo.py [pasta] - desenha a arte do launcher do zero, por codigo: nada vem do jogo nem de banco de imagens.

fundo.png   couro escuro, correntes e a roda, sem fogo (1920x1080)
fogo.png    o fogo que falta: clarear (screen) fundo.png com ele da a cena aprovada pelo dono. O launcher o faz ondular
cena.png    as duas juntas, com brasas paradas: so para a proposta (telas-proposta.html)
elo_*.png   elos de corrente soltos (barra de progresso)
Fogo: calor que nasce na roda, sobe, gira com ruido e esfria (adveccao semi-lagrangiana). Correntes: distancia ate a linha
do elo, altura do tubo, normal e luz. Tempo: ~1 min; memoria O(pixels).
"""
import os
import sys

import numpy as np
from PIL import Image, ImageFilter
from scipy.ndimage import gaussian_filter, map_coordinates, zoom

OUT = sys.argv[1] if len(sys.argv) > 1 else os.path.dirname(os.path.abspath(__file__))
W, H = 1920, 1080
CX, CY, R = 1430.0, 640.0, 300.0  # a roda
rng = np.random.default_rng(1973)
Y, X = np.mgrid[0:H, 0:W].astype(np.float32)


def noise(cells, shape=(H, W), seed=None, wrap=True):
    r = np.random.default_rng(seed) if seed is not None else rng
    cy, cx = max(2, int(cells * shape[0] / shape[1])), cells
    g = r.random((cy + 3, cx + 3)).astype(np.float32)
    yy = np.linspace(1, cy + 1, shape[0], endpoint=False)
    xx = np.linspace(1, cx + 1, shape[1], endpoint=False)
    return map_coordinates(g, np.meshgrid(yy, xx, indexing="ij"), order=3, mode="reflect").astype(np.float32)


def fbm(cells, octaves, shape=(H, W)):
    out, amp, tot = 0.0, 1.0, 0.0
    for o in range(octaves):
        out = out + amp * noise(cells * 2 ** o, shape)
        tot += amp
        amp *= 0.5
    return out / tot


def smooth(a, b, x):
    t = np.clip((x - a) / (b - a), 0, 1)
    return t * t * (3 - 2 * t)


# ---------------------------------------------------------------- fogo
def fire(iterations=210):
    k = 2  # metade da resolucao; o fogo e macio
    h, w = H // k, W // k
    y, x = np.mgrid[0:h, 0:w].astype(np.float32)
    dx, dy = x - CX / k, y - CY / k
    dist = np.hypot(dx, dy)
    ring = np.exp(-((dist - R / k) / 7.0) ** 2)
    ring *= 0.55 + 0.45 * smooth(-1.0, 0.6, dy / (R / k))  # nasce mais forte embaixo
    heat = np.zeros((h, w), np.float32)
    # ruido de rotacional: a velocidade gira sem criar nem sumir com calor
    pots = [gaussian_filter(rng.standard_normal((h * 2, w)).astype(np.float32), s, mode="wrap") for s in (34, 16, 7)]
    pots = [p / p.std() for p in pots]
    flick = [noise(46, (h, w), seed=100 + i) for i in range(6)]
    for i in range(iterations):
        u = np.zeros((h, w), np.float32)
        v = np.full((h, w), -2.6, np.float32)
        for p, amp, speed in zip(pots, (26.0, 15.0, 5.5), (1.6, 2.3, 3.1)):
            q = np.roll(p, -int(i * speed), axis=0)[:h]
            u += amp * np.gradient(q, axis=0)
            v += -amp * np.gradient(q, axis=1)
        v -= 1.7 * np.clip(heat, 0, 1)
        heat = map_coordinates(heat, [y - v, x - u], order=1, mode="constant")
        f = flick[(i // 9) % 6]
        heat = heat * 0.982 - 0.0052 + ring * (0.05 + 0.32 * smooth(0.42, 0.8, f))
        heat = np.clip(heat, 0, 1.6)
    heat = zoom(heat, k, order=1)[:H, :W]
    return heat


PAL = np.array([[0, 0, 0], [38, 6, 2], [120, 22, 6], [202, 55, 20], [238, 120, 28], [252, 196, 78], [255, 246, 214]], np.float32) / 255
STOPS = np.array([0, 0.12, 0.27, 0.46, 0.66, 0.9, 1.3], np.float32)


def fire_color(heat):
    return np.stack([np.interp(heat, STOPS, PAL[:, c]) for c in range(3)], -1).astype(np.float32)


# ---------------------------------------------------------------- correntes
def link(img, cx, cy, ang, length, width, tube, side, base=(0.34, 0.33, 0.33), glow=0.0, shade=1.0):
    """Um elo: anel alongado visto de frente (side=False) ou de lado."""
    pad = int(length / 2 + tube + 4)
    x0, x1, y0, y1 = int(cx - pad), int(cx + pad), int(cy - pad), int(cy + pad)
    ax0, ay0, ax1, ay1 = max(x0, 0), max(y0, 0), min(x1, img.shape[1]), min(y1, img.shape[0])
    if ax0 >= ax1 or ay0 >= ay1:
        return
    yy, xx = np.mgrid[ay0:ay1, ax0:ax1].astype(np.float32)
    c, s = np.cos(ang), np.sin(ang)
    lx, ly = (xx - cx) * c + (yy - cy) * s, -(xx - cx) * s + (yy - cy) * c
    half = length / 2 - width / 2
    if side:
        half = length / 2 - tube
        qx = lx - np.clip(lx, -half, half)
        d, nx, ny = np.hypot(qx, ly), qx, ly
    else:
        qx = lx - np.clip(lx, -half, half)
        rad = np.hypot(qx, ly) + 1e-4
        off = rad - (width / 2 - tube)
        d, nx, ny = np.abs(off), qx / rad * off, ly / rad * off
    inside = np.clip(tube - d + 0.5, 0, 1)
    z = np.sqrt(np.clip(tube ** 2 - d ** 2, 0, None))
    n = np.stack([nx * c - ny * s, nx * s + ny * c, z], -1) / max(tube, 1e-3)
    n /= np.linalg.norm(n, axis=-1, keepdims=True) + 1e-5
    key = np.array([-0.45, -0.75, 0.5]); key /= np.linalg.norm(key)
    to_fire = np.array([CX - cx, CY - cy, 60.0]); to_fire /= np.linalg.norm(to_fire)
    diff = np.clip(n @ key, 0, 1)
    spec = np.clip(n @ ((key + [0, 0, 1]) / np.linalg.norm(key + [0, 0, 1])), 0, 1) ** 70
    warm = np.clip(n @ to_fire, 0, 1) ** 1.6 * np.exp(-max(np.hypot(CX - cx, CY - cy) - R, 0) / 420.0)
    grain = noise(30, inside.shape, seed=int(abs(cx * 7 + cy * 13)) % 99991) * 0.9 + 0.5
    col = np.array(base)[None, None] * (0.05 + 0.75 * diff[..., None] ** 1.4) * grain[..., None] + 0.6 * spec[..., None] * grain[..., None]
    col = col + warm[..., None] * np.array([1.0, 0.30, 0.06]) * 0.7 * grain[..., None]
    col = col * shade + glow * np.array([1.0, 0.42, 0.1]) * (0.35 + 0.65 * diff[..., None])
    region = img[ay0:ay1, ax0:ax1]
    a = inside[..., None] * (region.shape[2] == 4 or 1)
    region[..., :3] = region[..., :3] * (1 - a) + np.clip(col, 0, 1.4) * a
    if region.shape[2] == 4:
        region[..., 3:] = np.maximum(region[..., 3:], inside[..., None])


def chain(img, points, length, width, tube, **kw):
    pts = np.array(points, np.float32)
    seg = np.r_[0, np.cumsum(np.hypot(*np.diff(pts, axis=0).T))]
    step = length - 2.15 * tube
    pos = np.arange(step / 2, seg[-1], step)
    at = lambda p: np.array([np.interp(p, seg, pts[:, 0]), np.interp(p, seg, pts[:, 1])])
    for parity in (1, 0):  # os de lado por baixo
        for i, p in enumerate(pos):
            if i % 2 == parity:
                (ax, ay), (bx, by) = at(p - 6), at(p + 6)
                (cx, cy) = at(p)
                link(img, cx, cy, np.arctan2(by - ay, bx - ax), length, width, tube, side=i % 2 == 1, **kw)


def curve(p0, p1, sag, n=80):
    t = np.linspace(0, 1, n)
    return [(p0[0] + (p1[0] - p0[0]) * a, p0[1] + (p1[1] - p0[1]) * a + sag * 4 * a * (1 - a)) for a in t]


def main():
    # couro: base escura com poros e vincos
    pores = fbm(150, 3)
    crease = 1 - np.abs(fbm(9, 5) - 0.5) * 9
    leather = 0.045 + 0.05 * fbm(4, 4) + 0.035 * (pores - 0.5) + 0.03 * np.clip(crease, 0, 1)
    gy, gx = np.gradient(gaussian_filter(pores, 0.8))
    leather = leather + (gx * -0.5 + gy * -0.9) * 0.55
    img = leather[..., None] * np.array([1.25, 0.62, 0.38], np.float32)

    heat = fire()
    glow = gaussian_filter(np.clip(heat, 0, 1), 95) * 1.5 + gaussian_filter(np.clip(heat, 0, 1), 30) * 0.45
    img = img * (0.55 + glow[..., None] * np.array([11.0, 5.2, 2.6]))

    # correntes de fundo, desfocadas e escuras
    back = np.dstack([img, np.zeros((H, W), np.float32)])
    chain(back, curve((-60, 90), (1180, -70), 210), 118, 66, 15, shade=0.34)
    chain(back, curve((820, 1130), (2010, 250), 120), 118, 66, 15, shade=0.5)
    soft = np.stack([gaussian_filter(back[..., c], 3.2) for c in range(4)], -1)
    img = img * (1 - soft[..., 3:]) + soft[..., :3] * soft[..., 3:] ** 0.15 * (soft[..., 3:] > 0.02) + img * 0

    # a roda: pneu, aro, raios e cubo
    d = np.hypot(X - CX, Y - CY) + 1e-3
    ang = np.arctan2(Y - CY, X - CX)
    tyre = smooth(R + 46, R + 42, d) * smooth(R - 34, R - 30, d)
    tread = 0.5 + 0.5 * np.sign(np.sin(ang * 64 + np.sign(d - R) * 0.6))
    tone = 0.035 + 0.05 * tread * smooth(R + 8, R + 40, d) + 0.05 * np.clip(-(Y - CY) / d, 0, 1)
    img = img * (1 - tyre[..., None]) + (tone[..., None] * np.array([1.5, 0.75, 0.5])) * tyre[..., None]
    rim = smooth(R - 30, R - 33, d) * smooth(R - 54, R - 51, d)
    shine = 0.10 + 0.5 * np.clip(np.cos(ang * 2 - 1.1), 0, 1) ** 6 + 0.18 * np.clip(np.sin(ang), 0, 1)
    img = img * (1 - rim[..., None]) + (shine[..., None] * np.array([1.0, 0.62, 0.36])) * rim[..., None]
    for k in range(40):  # raios finos, cruzados aos pares como em roda de moto
        a0 = (k // 2) * 2 * np.pi / 20 + (0.02 if k % 2 else -0.02)
        a1 = a0 + (0.36 if k % 2 else -0.36)
        px, py = CX + 44 * np.cos(a0), CY + 44 * np.sin(a0)
        qx, qy = CX + (R - 50) * np.cos(a1), CY + (R - 50) * np.sin(a1)
        ln = np.hypot(qx - px, qy - py)
        ux, uy = (qx - px) / ln, (qy - py) / ln
        along = (X - px) * ux + (Y - py) * uy
        across = -(X - px) * uy + (Y - py) * ux
        m = smooth(3.1, 2.0, np.abs(across)) * (along > 0) * (along < ln)
        shade = 0.10 + 0.55 * smooth(0.5, -1.6, across * np.sign(ux + 1e-6)) * (0.35 + 0.65 * np.clip(np.sin(along / 37 + k * 1.7), 0, 1))
        img = img * (1 - m[..., None]) + (shade[..., None] * np.array([1.0, 0.72, 0.5])) * m[..., None]
    hub = smooth(52, 49, d)
    img = img * (1 - hub[..., None]) + ((0.07 + 0.4 * np.exp(-((np.hypot(X - CX + 14, Y - CY + 20) - 20) / 7) ** 2) + 0.12 * (np.abs(d - 34) < 1.6))[..., None] * np.array([1.0, 0.6, 0.36])) * hub[..., None]

    # fogo atras da corrente que envolve a roda, corrente em brasa, fogo na frente
    col = fire_color(heat)
    cold = np.clip(img, 0, 1)  # a mesma cena, sem o fogo
    img = 1 - (1 - np.clip(img, 0, 1)) * (1 - np.clip(col * 0.9, 0, 1))
    t = np.linspace(0, 2 * np.pi, 400)
    around = [(CX + (R + 4) * np.cos(a), CY + (R + 4) * np.sin(a)) for a in t]
    chain(img, around, 72, 42, 10.5)
    chain(cold, around, 72, 42, 10.5)
    front = np.clip(col, 0, 1) * (0.07 + 0.6 * np.clip(noise(9), 0, 1) ** 2)[..., None]
    img = 1 - (1 - np.clip(img, 0, 1)) * (1 - front)

    # brasas: riscos curtos subindo
    embers = np.zeros((H, W, 3), np.float32)
    for _ in range(120):
        a = rng.uniform(0, 2 * np.pi)
        x0 = CX + rng.normal(0, 380) + 40 * np.cos(a)
        y0 = CY + R * 0.4 - rng.gamma(2.2, 210)
        if not (0 <= x0 < W - 1 and 0 <= y0 < H - 1):
            continue
        size = 0.6 + rng.gamma(1.1, 0.55)
        life = rng.uniform(0.25, 1.0) * min(1.0, 1.6 / size)
        dirx, diry, ln = rng.normal(0, 0.5), -1.0, rng.gamma(2.0, 6.0)
        for s in np.linspace(0, 1, 14):
            px, py = x0 + dirx * ln * s, y0 + diry * ln * s
            ix, iy = int(px), int(py)
            r = 6
            ys, xs = slice(max(iy - r, 0), iy + r + 1), slice(max(ix - r, 0), ix + r + 1)
            g = np.exp(-((X[ys, xs] - px) ** 2 + (Y[ys, xs] - py) ** 2) / (2 * size ** 2)) * life * 0.35
            embers[ys, xs] += g[..., None] * np.array([1.0, 0.55, 0.16])
    embers = embers + np.stack([gaussian_filter(embers[..., c], 7) for c in range(3)], -1) * 1.8
    burning = img
    img = 1 - (1 - np.clip(img, 0, 1)) * (1 - np.clip(embers, 0, 1))

    # fumaca, vinheta e o lado esquerdo escuro, onde vao as opcoes
    smoke = fbm(5, 5) * smooth(900, 100, Y) * 0.10
    haze = smoke[..., None] * np.array([0.9, 0.42, 0.22]) * smooth(500, 1500, X)[..., None]
    vig = 1 - 0.55 * smooth(0.55, 1.15, np.hypot((X - W * 0.62) / W, (Y - H * 0.55) / H) * 1.45)
    left = 0.34 + 0.66 * smooth(420, 1180, X)
    img, burning, cold = (np.clip((a + haze) * (vig * left)[..., None], 0, 1) for a in (img, burning, cold))
    grain = rng.normal(0, 0.006, (H, W, 1))
    save = lambda a, n: Image.fromarray((np.clip(a, 0, 1) * 255 + 0.5).astype(np.uint8)).save(os.path.join(OUT, n), optimize=True)
    save(img + grain, "cena.png")
    save(cold + grain, "fundo.png")
    save(1 - (1 - burning) / np.maximum(1 - cold, 0.02), "fogo.png")
    for name, side, glow in (("elo_frente", False, 0.0), ("elo_lado", True, 0.0), ("elo_frente_quente", False, 0.95), ("elo_lado_quente", True, 0.95)):
        tile = np.zeros((64, 96, 4), np.float32)
        link(tile, 48, 32, 0.0, 84, 46, 10, side, glow=glow, shade=0.9)
        save(tile, name + ".png")


if __name__ == "__main__":
    main()
