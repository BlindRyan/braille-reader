"""Render synthetic photos of embossed UEB braille for end-to-end testing."""
import numpy as np, subprocess, sys, os, random
from PIL import Image, ImageFilter

LOUIS = os.path.join(os.path.dirname(__file__), 'louis_test')
os.environ['LOUIS_TABLEPATH'] = os.path.join(os.path.dirname(__file__), '../app/src/main/assets/tables')

def to_braille(text, table='en-ueb-g2.ctb'):
    out = subprocess.run([LOUIS, table, '1'], input=text + '\n', capture_output=True, text=True).stdout.strip()
    return [ord(c) - 0x2800 for c in out]

def wrap(cells, width):
    lines, cur, word = [], [], []
    for c in cells + [0]:
        if c == 0:
            if len(cur) + len(word) + (1 if cur else 0) > width:
                lines.append(cur); cur = []
            if cur: cur.append(0)
            cur += word; word = []
        else:
            word.append(c)
    if cur: lines.append(cur)
    return lines

def render(lines, ppmm=9.0, light_az=None, light_el=None, verso=True, seed=0, rot=0.0, persp=0.0, flip=False, noise=0.03):
    rng = np.random.default_rng(seed)
    cellw, dot, linep, r = 6.2, 2.5, 10.0, 0.72
    W = int((max(len(l) for l in lines) * cellw + 30) * ppmm); H = int((len(lines) * linep + 30) * ppmm)
    hmap = np.zeros((H, W), np.float32)
    yy, xx = np.mgrid[-12:13, -12:13] / ppmm
    bump = np.clip(1 - (xx**2 + yy**2) / r**2, 0, None) ** 0.5 * 0.45
    def put(xmm, ymm, sgn):
        cx, cy = int(xmm * ppmm), int(ymm * ppmm)
        if 12 <= cx < W - 12 and 12 <= cy < H - 12:
            hmap[cy-12:cy+13, cx-12:cx+13] += sgn * bump
    for li, line in enumerate(lines):
        for ci, c in enumerate(line):
            for k in range(6):
                if c & (1 << k):
                    put(15 + ci * cellw + (k // 3) * dot + rng.normal(0, 0.05), 15 + li * linep + (k % 3) * dot + rng.normal(0, 0.05), 1)
    if verso:  # back side dents, interpoint offset
        for li in range(len(lines)):
            for ci in range(max(len(l) for l in lines)):
                bits = rng.integers(0, 64) if rng.random() < 0.7 else 0
                for k in range(6):
                    if bits & (1 << k):
                        put(15 + ci * cellw + cellw / 2 + (k // 3) * dot, 15 + li * linep + linep / 2 + (k % 3) * dot, -0.8)
    gy, gx = np.gradient(hmap, 1 / ppmm)
    az = np.deg2rad(light_az if light_az is not None else rng.uniform(0, 360))
    el = np.deg2rad(light_el if light_el is not None else rng.uniform(25, 55))
    L = np.array([np.cos(az) * np.cos(el), np.sin(az) * np.cos(el), np.sin(el)])
    n = np.stack([-gx, -gy, np.ones_like(gx)]); n /= np.linalg.norm(n, axis=0)
    shade = np.clip(np.tensordot(L, n, 1), 0, 1)
    paper = 0.85 + 0.05 * rng.standard_normal((H, W)).astype(np.float32)
    img = paper * (0.25 + 0.75 * shade / max(L[2], 0.2))
    gyy, gxx = np.mgrid[0:H, 0:W]
    img *= 0.8 + 0.3 * (gxx / W) * (0.5 + 0.5 * rng.random())  # lighting gradient
    img += noise * rng.standard_normal(img.shape)
    im = Image.fromarray(np.clip(img * 200, 0, 255).astype(np.uint8))
    im = im.filter(ImageFilter.GaussianBlur(0.8))
    if rot: im = im.rotate(rot, resample=Image.BICUBIC, expand=True, fillcolor=40)
    if persp:
        w, h = im.size; d = persp * w
        src = [(0, 0), (w, 0), (w, h), (0, h)]
        dst = [(d, d * 0.5), (w - d, 0), (w, h), (0, h - d * 0.3)]
        A = []; B = []
        for (x, y), (u, v) in zip(dst, src):
            A += [[x, y, 1, 0, 0, 0, -u * x, -u * y], [0, 0, 0, x, y, 1, -v * x, -v * y]]; B += [u, v]
        coef = np.linalg.solve(np.array(A, float), np.array(B, float))
        im = im.transform((w, h), Image.PERSPECTIVE, coef, Image.BICUBIC, fillcolor=40)
    if flip: im = im.rotate(180)
    return im

if __name__ == '__main__':
    texts = [
        "The quick brown fox jumps over the lazy dog. Knowledge is power, and braille opens doors for everyone who reads it.",
        "Take two tablets every four hours with water. Do not take more than eight tablets in twenty four hours. Keep out of reach of children.",
        "Welcome to the library. Our hours are Monday to Friday from nine in the morning until five in the afternoon. Please ask the staff for help.",
        "Once upon a time there was a little house beside a river. Every morning the children would run down to the water and listen to the birds.",
        "Elevator: Floor three. Washrooms are to your left. The emergency exit is at the end of the hall.",
    ]
    out = sys.argv[1]
    cases = []
    for i, t in enumerate(texts):
        for v in range(4):
            grade = 'en-ueb-g1.ctb' if (i == 4 and v == 3) else 'en-ueb-g2.ctb'
            lines = wrap(to_braille(t, grade), 30)
            kw = dict(seed=i * 10 + v, verso=(v % 2 == 0), rot=[0, 2.5, -4, 1][v], persp=[0, 0.03, 0.06, 0][v], flip=(v == 3 and i % 2 == 0), ppmm=[9, 7, 12, 8][v])
            im = render(lines, **kw)
            name = f'{out}/s{i}_{v}.png'; im.save(name)
            open(name[:-4] + '.txt', 'w').write(t + '\n' + grade + '\n')
            cases.append(name)
    print('\n'.join(cases))
