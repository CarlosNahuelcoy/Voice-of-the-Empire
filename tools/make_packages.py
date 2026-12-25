"""Makes what is published, in dist/ (run native/build.bat first). Uploads nothing.
  nexus/    full zip (program + mod), companion zip (only the program, for Workshop subscribers) and build-it-yourself zip
            (the full one without version.dll and vote_overlay.exe)
  workshop/ the mod folder, without the program, as the launcher uploads it
Checks first that nothing personal or left over goes in. The banner is made with
  python tools/make_cover.py <robot.png> mod/voice_of_the_empire/thumbnail.png dist/nexus/banner.png
Usage: python tools/make_packages.py"""
import hashlib, os, re, sys, zipfile
R = os.path.dirname(os.path.dirname(os.path.abspath(__file__))); J = os.path.join
MOD, D, NAME = J(R, 'mod/voice_of_the_empire'), J(R, 'dist'), 'voice_of_the_empire'
read = lambda p: open(p, 'rb').read()
descriptor = read(J(MOD, 'descriptor.mod')).decode('utf-8-sig')
VERSION = re.search(r'(?m)^version="([^"]+)"', descriptor)[1]

def tree(root, base):
    return {base + os.path.relpath(J(d, f), root).replace('\\', '/'): read(J(d, f)) for d, _, fs in os.walk(root) for f in fs}

program = {'version.dll': read(J(R, 'native/build/version.dll')), 'vote_overlay.exe': read(J(R, 'native/build/vote_overlay.exe')), **tree(J(R, 'native/vote_ui'), 'vote_ui/'),
           'VoiceOfTheEmpire-LICENSES.txt': b'Voice of the Empire\r\n===================\r\n\r\n' + read(J(R, 'LICENSE')) + b'\r\n\r\nWebView2 loader\r\n===============\r\n\r\nvote_overlay.exe contains the Microsoft Edge WebView2 loader, under this licence:\r\n\r\n' + read(J(R, 'native/third_party/webview2/LICENSE.txt'))}
mod = tree(MOD, NAME + '/')
clean = '\n'.join(l for l in descriptor.replace('\r', '').split('\n') if l.strip() and not l.startswith('remote_file_id'))
launcher = (clean + f'\npath="mod/{NAME}"\n').encode()   # the .mod file next to the folder, with a path good for everybody
if 'remote_file_id' in descriptor: sys.exit('NO: descriptor.mod has the Workshop number; Install.bat would never update the mod of those who use the zip')
docs = {n: read(J(R, 'publish', n)).replace(b'\r', b'').replace(b'\n', b'\r\n') for n in ('README.txt', 'LEEME.txt')}
docs = {n: b'\xef\xbb\xbf' + t for n, t in docs.items()}
for n in ('Install.bat', 'Uninstall.bat'):   # no BOM here: cmd would read it as part of the first command
    docs[n] = read(J(R, 'publish', n))
    if b'\r\n' not in docs[n] or b'\n' in docs[n].replace(b'\r\n', b''): sys.exit('NO: ' + n + ' needs Windows line ends')

user = os.environ.get('USERNAME', '').lower().encode()
for n, b in {**program, **mod, **docs, 'launcher': launcher}.items():
    low = b.lower()
    for bad in filter(None, (user, user.decode().encode('utf-16le'), b'c:/users/', b'c:\\users\\', b'remote_file_id' if n == 'launcher' else None)):
        if bad in low: sys.exit(f'NO: {n} contains {bad!r}')
    if '_vote_main_bottom' in n or n.endswith(('.obj', '.log', '.ini', '.tmp', '.old')): sys.exit('NO: left over ' + n)

g, m = '1 - Stellaris game folder/', '2 - Documents mod folder/'
full = {**docs, **{g + k: v for k, v in program.items()}, **{m + k: v for k, v in mod.items()}, m + NAME + '.mod': launcher}
companion = {**docs, **{g + k: v for k, v in program.items()}}
own = {k: v for k, v in full.items() if not k.endswith(('.dll', '.exe'))}   # for those who build the two programs themselves
os.makedirs(J(D, 'nexus'), exist_ok=True)
sums = []
for kind, files in (('full', full), ('companion', companion), ('build-it-yourself', own)):
    p = J(D, 'nexus', f'VoiceOfTheEmpire-{VERSION}-{kind}.zip')
    with zipfile.ZipFile(p, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for n in sorted(files): z.writestr(n, files[n])
    sums.append(hashlib.sha256(read(p)).hexdigest().upper() + '  ' + os.path.basename(p))
    print(os.path.relpath(p, R), len(files), 'files', round(os.path.getsize(p) / 1e6, 1), 'MB')
sums += [hashlib.sha256(program[n]).hexdigest().upper() + '  ' + n for n in ('version.dll', 'vote_overlay.exe')]
open(J(D, 'nexus', 'SHA256.txt'), 'w', newline='\n').write('\n'.join(sums) + '\n'); print('\n'.join(sums))
w = J(D, 'workshop'); wanted = {**mod, NAME + '.mod': launcher}
for n in set(tree(w, '')) - set(wanted): sys.exit('NO: dist/workshop has an extra file, look at it: ' + n)
for n, b in wanted.items():
    p = J(w, n); os.makedirs(os.path.dirname(p), exist_ok=True); open(p, 'wb').write(b)
print('dist/workshop', len(wanted), 'files', round(sum(map(len, wanted.values())) / 1e6, 1), 'MB')
for src, to in (('publish/nexus_description.txt', 'nexus/page_description.txt'), ('publish/nexus_summary.txt', 'nexus/page_summary.txt'), ('publish/workshop_description_en.txt', 'workshop_description_en.txt'), ('publish/workshop_description_es.txt', 'workshop_description_es.txt'), ('dist/nexus/banner.png', '../publish/banner.png')):
    open(J(D, to), 'wb').write(read(J(R, src)))
