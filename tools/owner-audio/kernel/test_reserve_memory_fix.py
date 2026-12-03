"""Regression checks using an explicitly supplied pinned kernel source file."""
from pathlib import Path
import subprocess
import sys
import tempfile
import reserve_memory_fix as f


def main():
    if len(sys.argv) != 2:
        raise SystemExit('usage: test_reserve_memory_fix.py /path/to/original/of_reserved_mem.c')
    original = Path(sys.argv[1]).read_bytes()
    expected = f.patched(original)
    assert expected != original and f.patched(expected) == expected
    cases = 2
    damaged = [original + b'\n', expected + b'\n']
    for old, new in f.REPLACEMENTS:
        damaged += [original.replace(old, new), expected.replace(new, new + new)]
    for content in damaged:
        try:
            f.patched(content)
        except ValueError:
            cases += 1
        else:
            raise AssertionError('accepted changed/partial source')
    with tempfile.TemporaryDirectory() as tmp:
        tree = Path(tmp)
        path = tree / f.SOURCE
        path.parent.mkdir(parents=True)
        path.write_bytes(original)
        script = Path(f.__file__).resolve()
        for args, content, code in [(['--check'], original, 0), ([], expected, 0),
                                     ([], expected, 0), (['--check'], expected, 0)]:
            result = subprocess.run([sys.executable, str(script), str(tree)] + args, capture_output=True)
            assert result.returncode == code and path.read_bytes() == content, result.stderr
            cases += 1
        invalid = expected + b'changed\n'
        path.write_bytes(invalid)
        result = subprocess.run([sys.executable, str(script), str(tree)], capture_output=True)
        assert result.returncode == 1 and path.read_bytes() == invalid
        cases += 1
    print('PASS:', cases, 'pinned reservation-fix installer cases')


if __name__ == '__main__':
    main()
