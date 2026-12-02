"""Update the enabled native Options plugin in place."""
import hashlib
import json
import os
from pathlib import Path
import re
import sys
import tempfile
import subprocess
from generate_art import generate

HERE = Path(__file__).resolve().parent
def install(game):
    raw = (game / 'mkw.ini').read_text(encoding='utf-8-sig')
    values = re.findall(r'(?im)^[ \t]*(?:mkw_)?mods[ \t]*=[ \t]*([^\r\n]*)', raw)
    names = values[-1].strip().strip('"').split(',') if values else []
    candidates = []
    for name in dict.fromkeys(n.strip() for n in names if n.strip()):
        if Path(name).name != name or name in ('.', '..'):
            raise ValueError('Unexpected active mod name: ' + name)
        mod = game / 'mods' / name
        dll = mod / 'plugin' / 'graphics.dll'
        if not dll.is_file():
            continue
        meta = json.loads((mod/'mod.json').read_bytes())
        image_hash = hashlib.sha256(json.dumps(meta.get('image'), sort_keys=True).encode()).hexdigest()
        if meta.get('name') == 'GraphicsNative' and image_hash == 'da0d4e4a6fecd66e526ece8d59431bd75466b4e601a66404fc34dd684772b136':
            candidates.append(dll)
    if len(candidates) != 1:
        raise RuntimeError('Expected one enabled GraphicsNative Options plugin. Found: ' + str(candidates))
    dll, = candidates
    with tempfile.TemporaryDirectory() as tmp:
        build = Path(tmp)
        generate(build)
        output = build/'graphics.dll'
        subprocess.run([game/'setup/zig/zig.exe', 'c++', '-target', 'x86_64-windows-gnu',
                        '-std=c++17', '-O2', '-shared', '-I', build,
                        HERE/'src/graphics.cpp', '-o', output], cwd=build, check=True)
        new = output.read_bytes()
    if new[:2] != b'MZ':
        raise ValueError('Expected a Windows plugin.')
    old = dll.read_bytes()
    if old != new:
        backups = game/'Options-plugin-backups'
        backups.mkdir(exist_ok=True)
        backup = backups/(dll.parent.parent.name+'-'+hashlib.sha256(old).hexdigest()[:16]+'.bak')
        with tempfile.TemporaryDirectory(dir=game) as tmp:
            replacement = Path(tmp)/'graphics.dll'
            if not backup.exists():
                replacement.write_bytes(old)
                os.replace(replacement, backup)
            if backup.read_bytes() != old:
                raise OSError('Backup verification failed: '+str(backup))
            replacement.write_bytes(new)
            if dll.read_bytes() != old:
                raise OSError('The active plugin changed. Retry after closing the game.')
            os.replace(replacement,dll)
    print('Installed home-screen Quit Game in',dll)

if __name__ == '__main__':
    install(Path(sys.argv[1]).resolve())
