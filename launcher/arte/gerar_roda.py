"""gerar_roda.py - chama da roda de carregamento (runtime/src/loading_overlay.cpp): 16 quadros em laco, desenhados por codigo.
Mesma simulacao de gerar_fundo.py em miniatura. Saida: roda_fogo.png (4 x 4 quadros) e ../../runtime/src/wheel_png.h, com ela e roda.png."""
import os
import numpy as np
from PIL import Image
from scipy.ndimage import gaussian_filter, map_coordinates
import gerar_fundo as g

A = os.path.dirname(os.path.abspath(__file__))
W, H, CX, CY, R, N, EXTRA, STEP = 160, 192, 80, 128, 50, 16, 8, 2
rng = np.random.default_rng(7)
y, x = np.mgrid[0:H, 0:W].astype(np.float32)
d = np.hypot(x - CX, y - CY)
ring = np.exp(-((d - R) / 3.4) ** 2)
pots = [gaussian_filter(rng.standard_normal((H * 6, W)).astype(np.float32), s, mode="wrap") for s in (13, 6)]
pots = [p / p.std() for p in pots]
flick = [g.noise(14, (H, W), seed=300 + i) for i in range(8)]
heat, frames = np.zeros((H, W), np.float32), []
for i in range(150 + (N + EXTRA) * STEP):
    u, v = np.zeros((H, W), np.float32), np.full((H, W), -1.5, np.float32)
    for p, amp, speed in zip(pots, (7.0, 3.6), (1.5, 2.4)):
        q = np.roll(p, -int(i * speed), axis=0)[:H]
        u += amp * np.gradient(q, axis=0)
        v += -amp * np.gradient(q, axis=1)
    heat = map_coordinates(heat, [y - v, x - u], order=1, mode="constant")
    heat = np.clip(heat * 0.968 - 0.006 + ring * (0.06 + 0.34 * g.smooth(0.4, 0.8, flick[(i // 5) % 8])), 0, 1.5)
    if i >= 150 and (i - 150) % STEP == 0:
        frames.append(heat.copy())
loop = [frames[i] if i >= EXTRA else frames[i] * (i / EXTRA) + frames[i + N] * (1 - i / EXTRA) for i in range(N)]
edge = g.smooth(0, 14, np.minimum(np.minimum(x, W - 1 - x), np.minimum(y, H - 1 - y)))
sheet = np.zeros((H * 4, W * 4, 3), np.float32)
for i, f in enumerate(loop):
    sheet[i // 4 * H:(i // 4 + 1) * H, i % 4 * W:(i % 4 + 1) * W] = g.fire_color(f * edge)
Image.fromarray((np.clip(sheet, 0, 1) * 255).astype(np.uint8)).quantize(128, dither=Image.Dither.NONE).save(os.path.join(A, "roda_fogo.png"), optimize=True)
with open(os.path.join(A, "..", "..", "runtime", "src", "wheel_png.h"), "w") as out:
    out.write("// Feito por launcher/arte/gerar_roda.py (ver launcher/CREDITOS.md). Nao editar.\n#pragma once\n")
    out.write(f"constexpr int kFlameWidth = {W}, kFlameHeight = {H}, kFlameFrames = {N}, kFlameColumns = 4;\n")
    out.write(f"constexpr float kFlameCentreX = {CX}.0f, kFlameCentreY = {CY}.0f, kFlameRadius = {R}.0f; // da roda, em pixels do quadro\n")
    for name, file in (("kWheelPng", "roda.png"), ("kFlamePng", "roda_fogo.png")):
        b = open(os.path.join(A, file), "rb").read()
        print(file, len(b), "bytes")
        out.write(f"constexpr unsigned char {name}[] = {{\n" + "\n".join(",".join(map(str, b[i:i + 40])) + "," for i in range(0, len(b), 40)) + "\n};\n")
