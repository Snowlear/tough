"""Compile every tests/*.tgh, run it and compare the exit code with its `// expect: N` line."""
import glob, os, re, subprocess, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', 'compiler'))
import toughc

failed = 0
out_dir = os.path.join(HERE, '..', '..', 'build', 'tests')
for src in sorted(glob.glob(os.path.join(HERE, '*.tgh'))):
    name = os.path.basename(src)
    expect = int(re.search(r'//\s*expect:\s*(-?\d+)', open(src).read()).group(1))
    exe = os.path.join(out_dir, name[:-4] + '.exe')
    try:
        toughc.compile_file(src, exe, console=True)
        got = subprocess.run([exe], timeout=10).returncode
    except Exception as ex:
        got = f'{type(ex).__name__}: {ex}'
    ok = got == expect
    failed += not ok
    print(f'{"PASS" if ok else "FAIL"}  {name:16} expected {expect}, got {got}')
print('all tests passed' if not failed else f'{failed} test(s) failed')
sys.exit(1 if failed else 0)
