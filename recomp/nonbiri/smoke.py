"""Exercise a Linux Ryojohen build with a local game, isolated from the player's settings."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('binary', type=Path)
    parser.add_argument('game', type=Path)
    args = parser.parse_args()
    binary, game = args.binary.resolve(), args.game.resolve()
    scratch = Path.home() / '.scratch'
    scratch.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=scratch) as root:
        work = Path(root)
        prefs = work / 'prefs'
        env = dict(os.environ, SDL_VIDEODRIVER='offscreen', SDL_AUDIODRIVER='dummy',
                   RECOMP_PREF_DIR=str(prefs), XDG_CACHE_HOME=str(work / 'cache'),
                   RECOMP_TICK_HZ='180', RECOMP_EXIT_AFTER='6')
        env.pop('DENGO_RYOJOHEN_DIR', None)

        def run(*args, **options):
            result = subprocess.run([binary, *args], cwd=work, env=dict(env, **options),
                                    stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=300)
            log = result.stdout.decode(errors='replace')
            if result.returncode or 'CSound::Term returned' not in log:
                raise RuntimeError(log[-2000:])

        # F10, change automatic distance to fixed, close, take a screenshot.
        run(game, '--settings', RECOMP_LAUNCHER_AUTOSTART='1', RECOMP_LAUNCHER_SHOT='0',
            RECOMP_KEYS='2000:79,2500:27,3000:79,4000:7b')
        assert (work / 'launcher-1.bmp').is_file()
        assert 'drawdistance = 0.30' in (prefs / 'graphics.ini').read_text()
        assert 'gamedir=' + str(game) in (prefs / 'game.ini').read_text()
        assert any((work / 'snapshot').glob('*.bmp'))
        run('--play')
        run(game / 'nonbiri.exe', game)
        bad = subprocess.run([binary, work, '--play'], cwd=work, env=env,
                             capture_output=True, timeout=30)
        assert bad.returncode == 1 and b'cddata' in bad.stderr
    print('Passed launcher, overlay, screenshot, saved path, legacy arguments and invalid folder')


if __name__ == '__main__':
    main()
