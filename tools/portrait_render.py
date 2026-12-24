"""Draws Stellaris portrait models: flat textured cards moved by a skeleton. The model file keeps the
cards in pieces; the idle animation is what puts them together, so the pose always comes from it."""
import numpy as np
from PIL import Image
import pdxmesh

def _mat(t, q, s):
    x, y, z, w = np.array(q, dtype=np.float64) / (np.linalg.norm(q) or 1)
    m = np.eye(4)
    m[:3, :3] = np.array([[1-2*(y*y+z*z), 2*(x*y-z*w), 2*(x*z+y*w)],
                          [2*(x*y+z*w), 1-2*(x*x+z*z), 2*(y*z-x*w)],
                          [2*(x*z-y*w), 2*(y*z+x*w), 1-2*(x*x+y*y)]]) * s
    m[:3, 3] = t
    return m

def load_pose(path, frame=0):
    """Animation file -> {bone: local 4x4 matrix} at a frame."""
    root = pdxmesh.load(path)
    info, samples = root.find('info'), root.find('samples')
    bones = [(b, b.props.get('sa', [''])[0]) for b in info.children]
    data = {c: np.array(samples.props.get(c, []), dtype=np.float64) if samples else np.array([]) for c in 'tqs'}
    width = {'t': 3, 'q': 4, 's': 1}
    count = {c: sum(1 for _, sa in bones if c in sa) for c in 'tqs'}
    seen = {'t': 0, 'q': 0, 's': 0}
    out = {}
    for b, sa in bones:
        v = {c: list(b.props[c]) for c in 'tqs'}
        for c in 'tqs':
            if c in sa:
                k = (frame * count[c] + seen[c]) * width[c]; seen[c] += 1
                if k + width[c] <= len(data[c]): v[c] = list(data[c][k:k + width[c]])
        out[b.name] = _mat(v['t'], v['q'], v['s'][0])
    return out

def skin(obj, mesh, pose):
    """Vertex positions of one mesh in the given pose."""
    p = np.array(mesh.props['p'], dtype=np.float64).reshape(-1, 3)
    sk, skel = mesh.find("skin"), obj and obj.find("skeleton")
    if pose is None or sk is None or skel is None: return p
    bones = {b.props['ix'][0]: b for b in skel.children}
    world, final = {}, {}
    def inv(b):
        m = np.eye(4); m[:3, :] = np.array(b.props['tx']).reshape(4, 3).T
        return m
    def get(i):
        if i not in world:
            b = bones[i]
            par = get(b.props['pa'][0]) if 'pa' in b.props else np.eye(4)
            if b.name in pose: loc = pose[b.name]
            else:   # not animated: keep where the model has it
                loc = np.linalg.inv(inv(b))
                if 'pa' in b.props: loc = inv(bones[b.props['pa'][0]]) @ loc
            world[i] = par @ loc
        return world[i]
    ix = np.array(sk.props['ix']).reshape(len(p), -1); w = np.array(sk.props['w'], dtype=np.float64).reshape(len(p), -1)
    ph = np.c_[p, np.ones(len(p))]
    out = np.zeros((len(p), 3)); total = np.zeros(len(p))
    for i in np.unique(ix):
        if i < 0 or i not in bones: continue
        ww = (w * (ix == i)).sum(1)
        if not ww.any(): continue
        out += ((ph @ (get(i) @ inv(bones[i])).T)[:, :3]) * ww[:, None]; total += ww
    ok = total > 1e-6
    out[ok] /= total[ok, None]; out[~ok] = p[~ok]
    return out

def _sample(tex, u, v):
    """Bilinear, wrapping, premultiplied alpha. tex: float32 premultiplied."""
    h, w = tex.shape[:2]
    x, y = u * w - 0.5, v * h - 0.5
    x0, y0 = np.floor(x).astype(np.int64), np.floor(y).astype(np.int64)
    fx, fy = (x - x0)[:, None].astype(np.float32), (y - y0)[:, None].astype(np.float32)
    a, b, c, d = tex[y0 % h, x0 % w], tex[y0 % h, (x0 + 1) % w], tex[(y0 + 1) % h, x0 % w], tex[(y0 + 1) % h, (x0 + 1) % w]
    return (a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + d * fx) * fy

def _draw(parts, box, scale):
    x0, y0, x1, y1 = box
    W, H = max(1, int(np.ceil((x1 - x0) * scale))), max(1, int(np.ceil((y1 - y0) * scale)))
    canvas = np.zeros((H, W, 4), dtype=np.float32)
    todo = []
    for n, (tex, p, uv, tri) in enumerate(parts):
        for t in tri: todo.append((-p[t, 2].mean(), n, t))
    todo.sort(key=lambda k: k[0])   # far to near (bigger z is farther); keeps file order on ties
    for _, n, t in todo:
        tex, p, uv, _ = parts[n]
        xs, ys = (p[t, 0] - x0) * scale, (y1 - p[t, 1]) * scale
        minx, maxx = int(max(0, np.floor(xs.min()))), int(min(W - 1, np.ceil(xs.max())))
        miny, maxy = int(max(0, np.floor(ys.min()))), int(min(H - 1, np.ceil(ys.max())))
        if minx > maxx or miny > maxy: continue
        den = (ys[1] - ys[2]) * (xs[0] - xs[2]) + (xs[2] - xs[1]) * (ys[0] - ys[2])
        if abs(den) < 1e-9: continue
        gx, gy = np.meshgrid(np.arange(minx, maxx + 1) + 0.5, np.arange(miny, maxy + 1) + 0.5)
        l0 = ((ys[1] - ys[2]) * (gx - xs[2]) + (xs[2] - xs[1]) * (gy - ys[2])) / den
        l1 = ((ys[2] - ys[0]) * (gx - xs[2]) + (xs[0] - xs[2]) * (gy - ys[2])) / den
        l2 = 1 - l0 - l1
        m = (l0 >= 0) & (l1 >= 0) & (l2 >= 0)
        if not m.any(): continue
        a, b, c = l0[m], l1[m], l2[m]
        col = _sample(tex, a * uv[t[0], 0] + b * uv[t[1], 0] + c * uv[t[2], 0], a * uv[t[0], 1] + b * uv[t[1], 1] + c * uv[t[2], 1])
        view = canvas[miny:maxy + 1, minx:maxx + 1]
        view[m] = view[m] * (1 - col[:, 3:4]) + col
    return canvas

def _pieces(mask):
    """Connected areas of a small mask -> [(size, row0, row1, col0, col1)]."""
    left, out = mask.copy(), []
    H, W = mask.shape
    for r0, c0 in zip(*np.where(mask)):
        if not left[r0, c0]: continue
        left[r0, c0] = False
        stack, n, a, b, c, d = [(r0, c0)], 0, r0, r0, c0, c0
        while stack:
            y, x = stack.pop(); n += 1
            a, b, c, d = min(a, y), max(b, y), min(c, x), max(d, x)
            for yy in range(max(0, y - 1), min(H, y + 2)):
                for xx in range(max(0, x - 1), min(W, x + 2)):
                    if left[yy, xx]: left[yy, xx] = False; stack.append((yy, xx))
        out.append((n, a, b, c, d))
    return out

def _frame(mask, x0, y1, s, unit):
    """The part of the drawing the game's camera shows. Models park eyelids, spare hair or texture
    sheets far from the body: start from the biggest piece near the centre and add only its neighbours."""
    ps = _pieces(mask)
    def central(p): return abs((x0 + (p[3] + p[4]) / 2 / s) * unit) < 6 and (y1 - (p[1] + p[2]) / 2 / s) * unit < 16
    near = [p for p in ps if central(p)] or ps
    box = list(max(near)[1:]); ps.remove(max(near))
    big = max(box[1] - box[0], box[3] - box[2])
    more = True
    while more:
        more = False
        for p in list(ps):
            if max(p[1] - box[1], box[0] - p[2], p[3] - box[3], box[2] - p[4]) <= big * 0.12:
                box = [min(box[0], p[1]), max(box[1], p[2]), min(box[2], p[3]), max(box[3], p[4])]
                ps.remove(p); more = True
    return box

def render(parts, size=512, ss=2, unit=1.0):
    """parts: list of (RGBA uint8 texture, positions, uvs, triangles). Returns the picture cropped to
    what is visible, its longest side `size` pixels. unit: the model's scale in the game."""
    pre = []
    for tex, p, uv, tri in parts:
        f = tex.astype(np.float32) / 255; f[..., :3] *= f[..., 3:4]
        pre.append((f, p, uv, tri))
    allp = np.concatenate([p[np.unique(tri)] for _, p, _, tri in pre])
    x0, y0, x1, y1 = allp[:, 0].min(), allp[:, 1].min(), allp[:, 0].max(), allp[:, 1].max()
    if y1 > 0 > y0 and y1 > -y0: y0 = 0.0   # the game's picture ends at the model's floor; below it there are cut bodies
    # first a small draw to find what is really visible, then the good one
    s = 256 / max(x1 - x0, y1 - y0)
    al = _draw(pre, (x0, y0, x1, y1), s)[..., 3] > 0.12
    if not al.any(): return None
    r0, r1, c0, c1 = _frame(al, x0, y1, s, unit)
    x0, x1, y0, y1 = x0 + (c0 - 1) / s, x0 + (c1 + 2) / s, y1 - (r1 + 2) / s, y1 - (r0 - 1) / s
    s = size * ss / max(x1 - x0, y1 - y0)
    a = _draw(pre, (x0, y0, x1, y1), s)
    H, W = a.shape[0] // ss, a.shape[1] // ss
    a = a[:H * ss, :W * ss].reshape(H, ss, W, ss, 4).mean((1, 3))
    a[..., :3] = np.where(a[..., 3:4] > 1e-3, a[..., :3] / np.maximum(a[..., 3:4], 1e-3), 0)
    return Image.fromarray((a * 255 + 0.5).clip(0, 255).astype(np.uint8), 'RGBA')
