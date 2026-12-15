"""Compare decoded Marshall facts, preserving duplicate sites but not row order."""
import difflib
import os
from pathlib import Path
import subprocess
import sys

FIXTURES = Path(__file__).resolve().parent / 'fixtures'
PACKET = FIXTURES.parents[1] / 'samples' / 'packet_demo'


def compare(name, expected, actual):
    diff = list(difflib.unified_diff(sorted(expected.splitlines()), sorted(actual.splitlines()),
                                     'expected', 'actual', lineterm=''))
    if diff:
        raise SystemExit(f'{name}: graph mismatch\n' + '\n'.join(diff))


def run(*cmd):
    return subprocess.run(cmd, text=True, stdout=subprocess.PIPE, check=True, timeout=60).stdout


def reject(status, diagnostic, *cmd):
    # An unrelated crash or missing executable is not a passing negative control.
    result = subprocess.run(cmd, text=True, capture_output=True, timeout=60)
    if result.returncode != status or diagnostic not in result.stderr:
        raise SystemExit(f'expected exit {status} and {diagnostic!r}: {result}')
    print(f'negative control: exit {status}, {diagnostic}')


def main(binaries, out, helper=None):
    binaries, out = Path(binaries).resolve(), Path(out).resolve()
    helper = Path(helper).resolve() if helper else binaries / 'check_graph'
    out.mkdir(parents=True, exist_ok=True)
    os.environ.update(HOME=str(out), MC_CHECK_FINDINGS='1', GIT_CEILING_DIRECTORIES=str(out.parent))

    def index(name, root, *files):
        paths = [root / file for file in files]
        args = ['--files', *paths]
        if name == 'packet_demo_from':
            manifest = out / 'files_from.txt'
            manifest.write_text(''.join(f'{path}\n' for path in paths))
            args = ['--files-from', manifest]
        target = out / f'{name}.marshal'
        target.unlink(missing_ok=True)
        run(binaries / 'introspect', *args, '--src-root', root, '--out', target)
        # Clang stores absolute FileRow SIDs; the other frontends use relative SIDs.
        facts = run(helper, target).replace(f'file:{root}/', 'file:')
        expected = 'packet_demo' if name == 'packet_demo_from' else name
        compare(name, (FIXTURES / f'{expected}.facts').read_text(), facts)
        findings = {'thread': 'unused fn:unused\nMT struct:Shared',
                    'packet_demo': 'unused fn:sim_is_empty', 'python': 'unused struct:Tally'}
        report = run(binaries / 'viewer', target, '--headless-check', '--prof-out', out / 'headless.spall')
        if 'viewer --headless-check: PASS' not in report:
            raise SystemExit(f'{name}: missing viewer result')
        flags = [s for s in report.splitlines() if s.startswith(('MT ', 'unused '))]
        compare(name + ' viewer', findings.get(expected, ''), '\n'.join(flags))
        return target

    packet = index('packet_demo', PACKET, 'sim.c', 'ui.c')
    index('packet_demo_from', PACKET, 'sim.c', 'ui.c')
    index('thread', FIXTURES, 'thread.c')
    index('cpp', FIXTURES / 'cpp', 'counter.cpp')
    index('unity', FIXTURES / 'unity', 'Meter.cs')
    index('python', FIXTURES / 'python', 'tally.py')
    asm = index('asm', FIXTURES / 'asm', 'start.asm')
    before = index('before', FIXTURES, 'clamp.c', 'before/state.c')
    after = index('after', FIXTURES, 'clamp.c', 'after/state.c')
    for name, prev, curr in [('diff', before, after), ('unchanged', after, after)]:
        target = out / f'{name}.marshal'
        target.unlink(missing_ok=True)
        run(binaries / 'diff_contracts', prev, curr, target)
        expected = (FIXTURES / 'diff.facts').read_text() if name == 'diff' else ''
        compare(name, expected, run(helper, '--diff', target))

    trace = out / 'hitch.spall'
    trace.unlink(missing_ok=True)
    spikes = run(binaries / 'viewer', packet, '--headless-check', '--check-spike', '--prof-out', trace)
    zones = run(binaries / 'mc_prof_dump', trace, '--spikes', '50')
    if 'scope=injected_hitch' not in spikes or not any(
            'injected_hitch' in line and 't=' in line for line in zones.splitlines()):
        raise SystemExit('injected hitch missing from spike log or trace')
    print(next(line for line in spikes.splitlines() if 'scope=injected_hitch' in line))
    dump = binaries / 'mc_dump'
    for symbol in ('sim_step', 'ui_render'):
        if f'fn {symbol}' not in run(dump, packet, '--fn', symbol).splitlines():
            raise SystemExit(f'mc_dump: expected {symbol}')
    reject(1, 'no function missing_symbol', dump, packet, '--fn', 'missing_symbol')
    reject(2, '--fn requires a name', dump, packet, '--fn')
    reject(1, '-CALL start 4 start', sys.executable, __file__, '--wrong-edge', helper, asm)
    print('Graph fixtures and structural diffs passed')


if __name__ == '__main__':
    if sys.argv[1:2] == ['--wrong-edge']:
        wrong = (FIXTURES / 'asm.facts').read_text().replace('CALL start 4 clear', 'CALL start 4 start')
        compare('asm', wrong, run(*sys.argv[2:]))
    else:
        main(*sys.argv[1:])
