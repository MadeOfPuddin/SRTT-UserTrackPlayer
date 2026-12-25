"""Builds the plugin and assembles the release:

    python make_release.py             # build + assemble
    python make_release.py --no-build  # reuse build\\UserTrackPlayer.asi

Output: dist\\SRTT-UserTrackPlayer_v<version>\\ and dist\\SRTT-UserTrackPlayer_v<version>.zip
(version from USERTRACKPLAYER_VERSION in src\\user_track_player.cpp).
"""
import os
import re
import shutil
import subprocess
import sys
import zipfile

ROOT = os.path.dirname(os.path.abspath(__file__))


def version():
    src = open(os.path.join(ROOT, 'src', 'user_track_player.cpp'), encoding='utf-8').read()
    return re.search(r'#define USERTRACKPLAYER_VERSION "([^"]+)"', src).group(1)


def main():
    ver = version()
    asi = os.path.join(ROOT, 'build', 'UserTrackPlayer.asi')
    if '--no-build' not in sys.argv:
        subprocess.check_call(['cmd', '/c', os.path.join(ROOT, 'build.bat')], cwd=ROOT)
    if not os.path.exists(asi):
        raise SystemExit('build\\UserTrackPlayer.asi missing -- run build.bat')

    name = f'SRTT-UserTrackPlayer_v{ver}'
    out = os.path.join(ROOT, 'dist', name)
    if os.path.exists(out):
        shutil.rmtree(out)
    os.makedirs(os.path.join(out, 'game_folder', 'mods'))

    def put(src, dst):
        shutil.copyfile(os.path.join(ROOT, src), os.path.join(out, dst))

    for f in ['README.md', 'CHANGELOG.md', 'THIRD_PARTY_LICENSES.md']:
        put(f, f)
    put('LICENSE', 'LICENSE.txt')
    put(asi, os.path.join('game_folder', 'UserTrackPlayer.asi'))
    put(os.path.join('pack', 'UserTrackPlayer.vpp_pc'), os.path.join('game_folder', 'mods', 'UserTrackPlayer.vpp_pc'))

    zpath = out + '.zip'
    with zipfile.ZipFile(zpath, 'w', zipfile.ZIP_DEFLATED) as z:
        for root, dirs, files in os.walk(out):
            dirs.sort()
            for f in sorted(files):
                full = os.path.join(root, f)
                z.write(full, os.path.join(name, os.path.relpath(full, out)))
    print(f'release: {out}\nzip:     {zpath} ({os.path.getsize(zpath) // 1024} KB)')


if __name__ == '__main__':
    main()
