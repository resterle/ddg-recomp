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
    parser.add_argument('--drive', action='store_true', help='also enter the tutorial and drive')
    parser.add_argument('--legacy-card', type=Path, help='test migration on a copy of an existing save')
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
        env.pop('DENGO_RYOJOHEN_EXE', None)
        card = Path('TAITO/nonbiri/BISLPM-65148ryojou/BISLPM-65148ryojou')
        if args.legacy_card:
            (prefs / card).parent.mkdir(parents=True)
            (prefs / card).write_bytes(args.legacy_card.read_bytes())

        def run(*args, **options):
            result = subprocess.run([binary, *args], cwd=work, env=dict(env, **options),
                                    stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=300)
            log = result.stdout.decode(errors='replace')
            if result.returncode or 'CSound::Term returned' not in log:
                raise RuntimeError(log[-2000:])
            assert '178 imports, 0 not implemented' in log
            return log

        # F10, change automatic distance to fixed, close, take a screenshot.
        run(game, '--settings', RECOMP_LAUNCHER_AUTOSTART='1', RECOMP_LAUNCHER_SHOT='0',
            RECOMP_KEYS='2000:79,2500:27,3000:79,4000:7b')
        assert (work / 'launcher-1.bmp').is_file()
        assert 'drawdistance = 0.30' in (prefs / 'graphics.ini').read_text()
        assert 'gamedir=' + str(game) in (prefs / 'game.ini').read_text()
        assert any((work / 'snapshot').glob('*.bmp'))
        if args.legacy_card:
            assert (prefs / 'AppData' / card).read_bytes() == args.legacy_card.read_bytes()
            assert (prefs / card).read_bytes() == args.legacy_card.read_bytes()
        log = run('--play', RECOMP_SHOT_AFTER='2,4')
        assert 'Imported legacy save' not in log
        assert log.count('PrintScreen: wrote') == 2
        run('W', '--play', DENGO_RYOJOHEN_DIR=str(game), DENGO_RYOJOHEN_EXE=str(game / 'nonbiri.exe'))
        run(game / 'nonbiri.exe', game)
        bad = subprocess.run([binary, work, '--play'], cwd=work, env=env,
                             capture_output=True, timeout=30)
        assert bad.returncode == 1 and b'cddata' in bad.stderr
        if args.drive:
            keys = ','.join(f'{at}:0d' for at in range(10000, 76001, 1500))
            keys += ',78000:51,78000:57,80000:25:20000,83000:28,84500:28,86000:28'
            log = run('--play', RECOMP_KEYS=keys, RECOMP_TRACE_PAD='1', RECOMP_TRACE_TICKS='1',
                      RECOMP_EXIT_AFTER='101', RECOMP_SHOT_AFTER='78,99', RECOMP_TICK_HZ='240')
            assert 'ticks:' in log and log.count('PrintScreen: wrote') == 2
            assert any(float(line.split('speed=')[1]) > 1 for line in log.splitlines()
                       if line.startswith('pad ') and 'speed=' in line), 'tram did not move'
            print('Passed tutorial departure')
    print('Passed launcher, overlay, screenshot, saved path, legacy arguments and invalid folder')


if __name__ == '__main__':
    main()
