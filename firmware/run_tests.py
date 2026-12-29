#!/usr/bin/env python3
"""Runs every test, as many at once as there are processors, and says only what failed and how long each took.

  python3 run_tests.py                 all of them
  python3 run_tests.py glass sync      only those with these in their names

CHIP is a copy of a real memory chip (../chip/chip.bin), for the few that need one. DECODER is po-backup-decode's po33_decode.py, if it's to be used to check backups."""
import concurrent.futures as cf, os, subprocess, sys, time
HERE = os.path.dirname(os.path.abspath(__file__)); CHIP = os.environ.get('CHIP', HERE + '/../chip/chip.bin'); LOGS = os.environ.get('LOGS', '/tmp/po33-tests'); os.makedirs(LOGS, exist_ok=True)
SUITES = [('grades',), ('recording', CHIP), ('patterns', CHIP), ('backup', CHIP), ('effects',), ('modes',), ('editing', CHIP), ('sync',), ('glass',), ('sounds',), ('emulate', CHIP), ('panel',), ('sleep',), ('desk',), ('saving',), ('book',), ('send',), ('banks',), ('app',), ('menus',), ('install',), ('fuzz', '60', '1', '2', '113', '114')]  # the slowest first
def file_of(name): return HERE + {'emulate': '/emulate.py', 'app': '/../app/test_live.py', 'install': '/../app/test_install.py', 'book': '/../app/test_book.py', 'send': '/../app/test_send.py', 'fuzz': '/fuzz.py'}.get(name, '/test_%s.py' % name)
def run(suite):
    name, *args = suite; f = file_of(name); t = time.time()
    env = dict(os.environ, OMP_NUM_THREADS='1', OPENBLAS_NUM_THREADS='1')
    with open('%s/%s.txt' % (LOGS, name), 'w') as log: r = subprocess.run([sys.executable, f, *args], stdout=log, stderr=subprocess.STDOUT, env=env, cwd=HERE).returncode
    text = open('%s/%s.txt' % (LOGS, name)).read().splitlines(); bad = [l.strip() for l in text if 'FAIL' in l and 'FAILED' not in l]; good = sum(l.strip().startswith('pass') for l in text)
    return name, r == 0 and not bad and good, good, bad or ([] if r == 0 else text[-3:]), time.time() - t
if __name__ == '__main__':
    want = sys.argv[1:]; todo = [s for s in SUITES if (not want or any(w in s[0] for w in want)) and os.path.exists(file_of(s[0]))]; t = time.time(); all_good = True
    if CHIP and not os.path.exists(CHIP): print('no copy of a real chip at %s, so leaving out: %s' % (CHIP, ', '.join(s[0] for s in todo if len(s) > 1 or s[0] == 'send'))); todo = [s for s in todo if len(s) == 1 and s[0] != 'send']
    with cf.ThreadPoolExecutor(os.cpu_count()) as pool:
        for name, good, n, bad, took in pool.map(run, todo):
            all_good &= bool(good); print('%s  %-10s %4d checks  %5.0f s' % ('pass' if good else 'FAIL', name, n, took), flush=True)
            for l in bad: print('        ' + l[:300])
    print('\n%s in %.1f minutes' % ('ALL PASS' if all_good else 'SOMETHING FAILED', (time.time() - t) / 60)); sys.exit(not all_good)
