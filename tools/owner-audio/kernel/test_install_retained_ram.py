"""Focused opt-in installer checks; inputs are the pinned original kernel files."""
from pathlib import Path
import hashlib
import subprocess
import sys
import tempfile
import install_ram as m


def need(value, message):
    if not value:
        raise AssertionError(message)


def snapshot(tree):
    return {str(p.relative_to(tree)): p.read_bytes() for p in tree.rglob('*') if p.is_file()}


def rejected(tree, **kwargs):
    before = snapshot(tree)
    try:
        m.install(tree, **kwargs)
    except ValueError:
        pass
    else:
        raise AssertionError('accepted changed or inconsistent installation')
    need(snapshot(tree) == before, 'rejection changed a destination')


def main():
    if len(sys.argv) != 3:
        raise SystemExit('usage: test_install_retained_ram.py original-of_reserved_mem.c original-Makefile')
    original = Path(sys.argv[1]).read_bytes()
    make = Path(sys.argv[2]).read_bytes()
    need(hashlib.sha256(original).hexdigest() == m.fix.ORIGINAL_SHA, 'wrong original source')
    need(hashlib.sha256(make).hexdigest() == m.MAKE_SHA, 'wrong original Makefile')
    cases = 0
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        for mode in ('original', 'fixed', 'cold'):
            tree = root / mode
            source = tree / m.fix.SOURCE
            source.parent.mkdir(parents=True)
            source.write_bytes(original if mode == 'original' else m.fix.patched(original))
            (source.parent / 'Makefile').write_bytes(make)
            if mode == 'cold':
                cold = m.install(tree)
                # Independently reconstruct exactly the old five-file output.
                need(len(cold) == 5, 'default changed file count')
                need(cold[source] == m.fix.patched(original) + m.SUFFIX, 'default source changed')
                need(cold[source.parent / 'Makefile'] == make + m.MAKE_SUFFIX, 'default Makefile changed')
                for dst, src in ((source.parent / 'aproc_ram_owner.inc', 'aproc_ram_owner.inc'),
                                 (source.parent / 'owner_aproc_ram_init.c', 'owner_aproc_ram_init.c'),
                                 (tree / 'include/linux/owner_aproc_ram.h', 'owner_aproc_ram.h')):
                    need(cold[dst] == (m.ROOT / src).read_bytes(), 'cold addition changed')
                cases += 1
            before = snapshot(tree)
            expected = m.install(tree, check=True, retained=True)
            need(snapshot(tree) == before and len(expected) == 8, 'check wrote or wrong file count')
            m.install(tree, retained=True)
            need(all(p.read_bytes() == content for p, content in expected.items()), 'wrong install bytes')
            before = snapshot(tree)
            m.install(tree, retained=True)
            m.install(tree, check=True, retained=True)
            need(snapshot(tree) == before, 'not idempotent')
            need(source.read_bytes() == m.fix.patched(original) + m.SUFFIX + m.RETAINED_SUFFIX,
                 'wrong appended native bodies')
            need((source.parent / 'Makefile').read_bytes() == make + m.MAKE_SUFFIX + m.RETAINED_MAKE_SUFFIX,
                 'wrong separate registration units')
            cases += 3
            rejected(tree)  # Explicit opt-in remains necessary; no silent downgrade.
            cases += 1
            for path in expected:
                content = path.read_bytes()
                path.write_bytes(content + b'changed\n')
                rejected(tree, retained=True)
                path.write_bytes(content)
                cases += 1
            # A truncated retained source or Makefile cannot masquerade as a
            # completed cold install while the other suffix remains installed.
            for path, suffix in ((source, m.RETAINED_SUFFIX),
                                 (source.parent / 'Makefile', m.RETAINED_MAKE_SUFFIX)):
                content = path.read_bytes()
                path.write_bytes(content[:-len(suffix)])
                rejected(tree, retained=True)
                path.write_bytes(content)
                cases += 1
        # Existing changed retained additions are rejected BEFORE adding any
        # other files; partial edits cannot leak out of preflight.
        tree = root / 'changed-addition'
        source = tree / m.fix.SOURCE
        source.parent.mkdir(parents=True)
        source.write_bytes(original); (source.parent / 'Makefile').write_bytes(make)
        (source.parent / 'aproc_retained_ram_owner.inc').write_bytes(b'untrusted\n')
        rejected(tree, retained=True); cases += 1
        tree = root / 'cli'
        source = tree / m.fix.SOURCE
        source.parent.mkdir(parents=True)
        source.write_bytes(original); (source.parent / 'Makefile').write_bytes(make)
        before = snapshot(tree)
        result = subprocess.run([sys.executable, '-B', str(m.ROOT / 'install_ram.py'), str(tree),
                                 '--retained', '--check'], capture_output=True, text=True)
        need(result.returncode == 0 and 'eight owner RAM files' in result.stdout, 'CLI check failed')
        need(snapshot(tree) == before, 'CLI check wrote')
        result = subprocess.run([sys.executable, '-B', str(m.ROOT / 'install_ram.py'), str(tree),
                                 '--retained'], capture_output=True, text=True)
        need(result.returncode == 0, 'CLI installation failed')
        cases += 2
    print('PASS:', cases, 'retained installer cases; cold default bytes preserved')


if __name__ == '__main__':
    main()
