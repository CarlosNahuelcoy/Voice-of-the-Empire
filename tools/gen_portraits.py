"""Builds the portrait gallery of the adviser window: one picture per portrait key (and a female
variant for keys that change with gender), rendered from the game's own portrait models.
Usage: python gen_portraits.py <Stellaris folder> <output folder> [keys...]   (all of them: ten minutes)
Writes <key>.webp, <key>_f.webp and index.json ({key: {"m": file, "f": file}})."""
import os, re, sys, glob, json
import numpy as np
from PIL import Image
import pdxmesh
from portrait_render import render, skin, load_pose

G, OUT = sys.argv[1], sys.argv[2]
os.makedirs(OUT, exist_ok=True)

def read(p): return open(p, encoding='utf-8-sig', errors='ignore').read()
def strip(t): return re.sub(r'#[^\n]*', '', t)

def blocks(text):
    """Top-level 'name = { ... }' blocks of a file -> {name: body}."""
    out, i, n = {}, 0, len(text)
    pat = re.compile(r'([A-Za-z0-9_.\-]+)\s*=\s*\{')
    while True:
        m = pat.search(text, i)
        if not m: break
        depth, j = 1, m.end()
        while j < n and depth:
            if text[j] == '{': depth += 1
            elif text[j] == '}': depth -= 1
            j += 1
        out[m.group(1)] = text[m.end():j - 1]
        i = j
    return out

def sub(body, name):
    m = re.search(r'(?<![A-Za-z0-9_])' + name + r'\s*=\s*\{', body)
    if not m: return None
    depth, j = 1, m.end()
    while j < len(body) and depth:
        if body[j] == '{': depth += 1
        elif body[j] == '}': depth -= 1
        j += 1
    return body[m.end():j - 1]

def val(body, name):
    m = re.search(r'(?<![A-Za-z0-9_])' + name + r'\s*=\s*"?([^"\s}]+)"?', body)
    return m.group(1) if m else None

def top(text, word):
    """Bodies of every 'word = { ... }' block."""
    for m in re.finditer(r'(?<![A-Za-z0-9_])' + word + r'\s*=\s*\{', text):
        yield sub(text[m.start():], word) or ''
NAMES = 'portraits selectors mesh2scale ent2mesh mesh2file ent2idle mesh2anim anim2file carries dds keys'.split()
def load_game():
    """Reads the game's portrait tables; only once, the drawing processes get a copy."""
    global portraits, selectors, mesh2scale, ent2mesh, mesh2file, ent2idle, mesh2anim, anim2file, carries, dds, keys
    # portrait definitions
    portraits = {}
    for f in glob.glob(G + '/gfx/portraits/portraits/*.txt'):
        t = strip(read(f))
        for wrapper in ('portraits', 'portrait_groups'):
            for w in top(t, wrapper):   # a file may have several
                for k, b in blocks(w).items(): portraits.setdefault(k, b)
    # selectors (clothes / hair)
    selectors = {}
    for f in glob.glob(G + '/gfx/portraits/asset_selectors/*.txt'):
        for k, b in blocks(strip(read(f))).items():
            selectors[k] = val(b, 'default')
    # entities -> mesh names -> files
    mesh2scale, ent2mesh, mesh2file, ent2idle, mesh2anim, anim2file, carries = {}, {}, {}, {}, {}, {}, {}
    for f in glob.glob(G + '/gfx/models/**/*.asset', recursive=True):
        t = strip(read(f))
        for b in top(t, 'entity'):
            name, mesh = val(b, 'name'), val(b, 'pdxmesh')
            hung = re.search(r'"([^"]+)"\s*$', sub(b, 'attach') or '')
            if name and mesh == 'locator_mesh' and hung: carries[name] = hung.group(1)   # only holds another entity
            if not name or not mesh: continue
            ent2mesh[name] = mesh
            states = {}
            for st in top(b, 'state'):
                if val(st, 'animation'): states.setdefault(val(st, 'name'), val(st, 'animation'))
            ent2idle[name] = states.get(val(b, 'default_state')) or states.get('idle') or next(iter(states.values()), None)
        for b in top(t, 'animation'):
            if val(b, 'name') and val(b, 'file'): anim2file[val(b, 'name')] = os.path.join(os.path.dirname(f), val(b, 'file'))
    for f in glob.glob(G + '/gfx/models/**/*.gfx', recursive=True):
        for b in top(strip(read(f)), 'pdxmesh'):
            name = val(b, 'name')
            if not name or not val(b, 'file'): continue
            mesh2file[name] = val(b, 'file'); mesh2scale[name] = float(val(re.sub(r'\{[^{}]*\}', '', b), 'scale') or 1)
            mesh2anim[name] = {val(a, 'id'): val(a, 'type') for a in top(b, 'animation')}

    # every portrait texture by file name, for materials that name their own texture
    dds = {}
    for f in glob.glob(G + '/gfx/models/portraits/**/*.dds', recursive=True):
        dds.setdefault(os.path.basename(f).lower(), f)

    # every key used by the portrait sets the game offers
    keys = []
    for f in glob.glob(G + '/common/portrait_sets/*.txt'):
        for m in re.finditer(r'portraits\s*=\s*\{([^}]*)\}', strip(read(f))):
            for q in re.findall(r'"([^"]+)"', m.group(1)):
                if q not in keys and q != 'paragon03' and ' ' not in q: keys.append(q)   # paragon03 is a leftover placeholder
    return {n: globals()[n] for n in NAMES}
def use(tables): globals().update(tables)

def pose_of(ent):
    """The idle pose of an entity, or None if the model has no animation."""
    anims = mesh2anim.get(ent2mesh.get(ent, ''), {})
    f = anim2file.get(anims.get(ent2idle.get(ent) or '', '') or next(iter(anims.values()), '') or '')
    if f and not os.path.exists(f): f = os.path.join(G, 'gfx/models/portraits', os.path.basename(f))
    return load_pose(f) if f and os.path.exists(f) else None

texcache = {}
def tex(path):
    if not path: return None
    p = path if os.path.isabs(path) else os.path.join(G, path)
    if not os.path.exists(p):
        p = dds.get(os.path.basename(path).lower())
        if not p: return None
    if p not in texcache:
        try: texcache[p] = np.array(Image.open(p).convert('RGBA'))
        except Exception: texcache[p] = None
    return texcache[p]

def first_tex(body, name):
    b = sub(body, name)
    if b:
        m = re.search(r'"([^"]+\.dds)"', b)
        if m: return m.group(1)
    return None

def render_key(key):
    b = portraits.get(key)
    if not b: return None
    ent = val(b, 'entity'); ent = carries.get(ent, ent)
    meshfile = mesh2file.get(ent2mesh.get(ent, ''), '')
    if not meshfile: return None
    mp = os.path.join(G, meshfile)
    if not os.path.exists(mp): return None
    char = first_tex(b, 'character_textures') or first_tex(b, 'textures')
    clothes = selectors.get(val(b, 'clothes_selector') or '', None)
    hair = selectors.get(val(b, 'attachment_selector') or '', None)
    parts, pose = [], pose_of(ent)
    if pose is None: print('sin animación:', key)
    objs = [o for g in pdxmesh.load(mp).children if g.name == 'object' for o in g.children]
    first = next((o for o in objs if o.find('skeleton')), None)
    for obj in objs:
      for n in obj.children:
        if n.name != 'mesh' or 'tri' not in n.props or 'u0' not in n.props: continue
        mat = n.find('material'); shader = (mat.props.get('shader', [''])[0] if mat else '')
        own = mat.props.get('diff', [''])[0] if mat else ''
        if 'Clothes' in shader: t = tex(clothes) if clothes and clothes != 'no_texture' else (None if clothes == 'no_texture' else tex(own))
        elif 'Hair' in shader or 'Attachment' in shader: t = tex(hair) if hair and hair != 'no_texture' else (None if hair == 'no_texture' else tex(own))
        else: t = tex(char) if char else tex(own)
        if t is None: continue
        p = skin(first, n, pose)   # each piece has its own copy of the skeleton, not always right: the game goes by the first
        uv = np.array(n.props['u0'], dtype=np.float32).reshape(-1, 2)
        tri = np.array(n.props['tri'], dtype=np.int64).reshape(-1, 3)
        parts.append((t, p, uv, tri))
    if not parts: return None
    return render(parts, unit=mesh2scale.get(ent2mesh.get(ent, ''), 1))

def variants(key):
    """Group keys (human, aqu1...) pick a portrait by gender: first male and first female entry."""
    b = portraits.get(key, '')
    if val(b, 'entity'): return {'m': key}
    out = {}
    gs = sub(b, 'game_setup') or sub(b, 'species') or b
    for m in re.finditer(r'add\s*=\s*\{', gs):
        body = sub(gs[m.start():], 'add') or ''
        trig = sub(body, 'trigger') or ''
        lst = sub(body, 'portraits') or ''
        q = re.findall(r'"?([A-Za-z0-9_]+)"?', lst)
        if not q: continue
        g = 'f' if 'female' in trig else 'm'
        out.setdefault(g, q[0])
    d = val(b, 'default')
    if 'm' not in out and d: out['m'] = d
    return out

def job(key):
    entry = {}
    for g, real in variants(key).items():
        try: im = render_key(real)
        except Exception as e: print('fallo', key, real, repr(e)); im = None
        if im is None: continue
        name = key + ('_f' if g == 'f' else '') + '.webp'
        im.save(os.path.join(OUT, name), 'WEBP', quality=86, method=6)
        entry[g] = name
    return key, entry

if __name__ == '__main__':
    from multiprocessing import Pool
    tables = load_game()
    if len(sys.argv) > 3: keys = sys.argv[3:]   # only some, for trying things out
    with Pool(max(1, (os.cpu_count() or 4) * 2 // 3), use, (tables,)) as pool: results = pool.map(job, keys, chunksize=2)
    index = {k: e for k, e in results if e}
    print('sin imagen:', [k for k, e in results if not e])
    path = os.path.join(OUT, 'index.json')
    if len(sys.argv) > 3 and os.path.exists(path): index = {**json.load(open(path)), **index}
    json.dump(index, open(path, 'w'), indent=0)
    print(len(index), 'de', len(keys), 'retratos')
