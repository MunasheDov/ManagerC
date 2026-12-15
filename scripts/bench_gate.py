#!/usr/bin/env python3
"""Benchmark already-built ManagerC binaries. Print a report; never append history.

Cold means an empty TU cache, not an empty OS page cache. Each round builds
that cache, reuses it unchanged, then edits one source file in the copy.
"""
import argparse
import csv
import datetime
import math
import os
from pathlib import Path
import re
import shutil
import statistics
import subprocess
import tempfile
import time
from collections import defaultdict

ROOT = Path(__file__).resolve().parents[1]
BIN = ROOT / 'bin'
TUS = {'.c', '.cpp', '.cc', '.cxx'}
SOURCES = TUS | {'.asm', '.s', '.S', '.uasm', '.py', '.cs'}
HEADERS = {'.h', '.hpp', '.hxx', '.hh', '.inl', '.inc', '.ipp'}
SKIP = {'bin', 'build', 'node_modules', 'Library', 'Temp', 'obj', '__pycache__'}


def copy_sources(root, work, manager):
    """Don't import caches, links, review files or absolute compile commands."""
    files = []
    if work.resolve().is_relative_to(root.resolve()):
        raise RuntimeError('temporary directory must be outside the measured tree')
    for base, dirs, names in os.walk(root):
        base = Path(base)
        dirs[:] = [d for d in dirs if not d.startswith('.') and d not in SKIP
                   and not (base / d).is_symlink()]
        if manager and base == root:
            dirs[:] = [d for d in dirs if d in ('src', 'include', 'third_party')]
            continue
        for name in names:
            path = base / name
            # Unity resolves scene and prefab wiring from sidecars in the project tree.
            if path.suffix not in SOURCES | HEADERS | {'.meta', '.unity', '.prefab', '.asset'} or path.is_symlink() or not path.is_file():
                continue
            rel = path.relative_to(root)
            dest = work / rel
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(path, dest)
            if rel.suffix in SOURCES and rel.parts[0] not in ('third_party', 'vendor'):
                files.append(rel)
    return sorted(files)


def run(cmd, work, env):
    return subprocess.run(cmd, cwd=work, env=env, stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, text=True, errors='replace', timeout=300)


def measure(cmd, name, samples, work, env, perf):
    # GNU time records this child, unlike the cumulative RUSAGE_CHILDREN peak.
    timer = shutil.which('time')
    if timer:
        cmd = [timer, '-f', '%M', '-o', 'rss'] + cmd
    if perf:
        cmd = perf + cmd
    start = time.perf_counter()
    result = run(cmd, work, env)
    elapsed = (time.perf_counter() - start) * 1000
    if result.returncode:
        raise RuntimeError(f'{name} exited {result.returncode}: {result.stdout[-500:]}')
    samples[name + '.wall_ms'].append(elapsed)
    if timer:
        samples[name + '.rss_MiB'].append(int((work / 'rss').read_text()) / 1024)
    if perf:
        counts = samples[name + '.instructions']
        for line in (work / 'perf.csv').read_text().splitlines():
            count = line.partition(';')[0].strip()
            if count.isdigit() and ';instructions;' in line:
                counts.append(int(count))
    return result.stdout


def headless_metrics(work, env, samples):
    # The check builds FileTU twice (open, check). Report per-call time, not total.
    dump = BIN / 'mc_prof_dump'
    zones = {'index_decode': 'decode_ms', 'layout_build_total': 'FileTU.layout_ms'}
    for metric in zones.values():
        samples['headless.' + metric]
    if not dump.is_file() or not (work / 'bench.spall').is_file():
        return
    result = run([dump, 'bench.spall'], work, env)
    if result.returncode == 0:
        for line in result.stdout.splitlines():
            fields = line.split()
            if len(fields) == 5 and fields[0] in zones:
                samples['headless.' + zones[fields[0]]].append(float(fields[3]))


def gui_metrics(path, samples):
    with path.open() as stream:
        rows = list(csv.DictReader(stream))
    if len(rows) != 60 or len({row['view'] for row in rows}) != 5:
        raise RuntimeError('incomplete bench_views output')
    for row in rows:
        for field in ('layout_ms', 'first_frame_ms', 'input_ms', 'frame_ms'):
            if field == 'first_frame_ms' and row['view'] != 'FileTU':
                continue  # Startup is measured once per viewer, not once per view.
            values = samples[f"gui.{row['view']}.{field}"]
            value = float(row.get(field) or -1)
            if value >= 0 and math.isfinite(value):
                values.append(value)


def report(samples):
    for key, values in samples.items():
        if not values:
            print(f'  {key}: unavailable')
            continue
        line = f'  {key}: n={len(values)} median={statistics.median(values):.3f}'
        if len(values) > 1:
            q1, _, q3 = statistics.quantiles(values, method='inclusive')
            line += f' IQR={q3-q1:.3f}'
        else:
            line += ' IQR=unavailable'
        if key.endswith('.frame_ms'):
            ordered = sorted(values)
            for p in (95, 99):
                line += f' p{p}={ordered[math.ceil(len(values)*p/100)-1]:.3f}'
            line += f' worst={max(values):.3f}'
        if key.endswith('.rss_MiB'):
            line += f' peak={max(values):.3f}'
        print(line)


def benchmark(label, root, work, args):
    files = copy_sources(root, work, label == 'ManagerC')
    if not files:
        if label == 'ManagerC':
            raise RuntimeError('ManagerC: no sources')
        print(f'{label}: unavailable (no sources)')
        return
    tus = [f for f in files if f.suffix in TUS]
    edit = (tus or files)[0]
    phases = ('cold', 'warm', 'incremental') if tus else ('full',)
    if not tus:
        print('  No libclang TUs: measure full indexing, not fictitious cache hits.')
    original = (work / edit).read_bytes()
    print(f'{label}: {len(files)} sources, {len(tus)} cacheable TUs' +
          (f', edit={edit}' if tus else ''), flush=True)
    (work / 'files.txt').write_text(''.join(f'{f}\n' for f in files))
    includes = ['.', 'include', 'src', 'third_party', 'third_party/imgui',
                'third_party/imgui/backends', 'third_party/marshal', 'third_party/stb']
    index = [BIN / 'introspect', '--files-from', 'files.txt', '--out', 'index.marshal',
             '--src-root', '.', *['-I' + d for d in includes], '-I/usr/include/SDL2']
    viewer = [BIN / 'viewer', work / 'index.marshal', '--prof-out', 'bench.spall']
    (work / 'bench.script').write_text('bench_views views.csv\nquit\n')
    env = dict(os.environ, HOME=str(work), TMPDIR=str(work), MC_DEBUG='1', MC_NO_CACHE='0',
               XDG_CONFIG_HOME=str(work), XDG_CACHE_HOME=str(work), XDG_STATE_HOME=str(work),
               GIT_CEILING_DIRECTORIES=str(work.parent), LC_ALL='C')
    perf = ['perf', 'stat', '-x;', '-o', 'perf.csv', '-e', 'instructions', '--']
    if not shutil.which('perf') or run(perf + ['true'], work, env).returncode:
        print('  perf stat instructions: unavailable')
        perf = []
    if not shutil.which('time'):
        print('  RSS: unavailable')
    gui = not args.no_gui and any(env.get(k) for k in ('DISPLAY', 'WAYLAND_DISPLAY', 'SDL_VIDEODRIVER'))
    if not gui:
        print('  GUI layout/first frame/input/frame tails: unavailable (disabled or no display)')
    samples = defaultdict(list)
    for trial in range(args.trials + 1):
        current = samples if trial else defaultdict(list)  # discard warmup
        cache = work / '.managerc_tucache'
        if cache.exists():
            shutil.rmtree(cache)
        (work / edit).write_bytes(original)
        for phase in phases:
            if phase == 'incremental':
                (work / edit).write_bytes(original + b'\n\n')  # change size even on coarse clocks
            (work / 'index.marshal').unlink(missing_ok=True)
            log = measure(index, phase, current, work, env, perf)
            hits = re.search(r'tucache (\d+)/(\d+) hits', log)
            count = int(hits[1]) if hits else 0
            if tus:
                current[phase + '.TU_hits'].append(count)
                if (phase == 'warm' and count != len(tus)) or (phase == 'incremental' and count == len(tus)):
                    raise RuntimeError(f'{phase}: unexpected cache hits {count}/{len(tus)}')
        (work / 'bench.spall').unlink(missing_ok=True)
        measure(viewer + ['--headless-check'], 'headless', current, work, env, perf)
        headless_metrics(work, env, current)
        if gui:
            csv_path = work / 'views.csv'
            csv_path.unlink(missing_ok=True)
            measure(viewer + ['--script', 'bench.script'], 'gui', current, work, env, perf)
            gui_metrics(csv_path, current)
    report(samples)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--trials', type=int, default=5)
    parser.add_argument('--ramshackle', type=Path, default=os.getenv('RAMSHACKLE', 'Ramshackle'))
    parser.add_argument('--only-ramshackle', action='store_true')
    parser.add_argument('--build', default='unavailable (prebuilt binaries)')
    parser.add_argument('--no-gui', action='store_true')
    args = parser.parse_args()
    if args.trials < 1:
        parser.error('--trials must be positive')
    revision = subprocess.run(['git', 'rev-parse', '--short', 'HEAD'], cwd=ROOT,
                              capture_output=True, text=True).stdout.strip() or 'unavailable'
    print(f'{datetime.datetime.now().astimezone().isoformat(timespec="seconds")} '
          f'rev={revision} build={args.build} warmup=1 trials={args.trials}')
    with tempfile.TemporaryDirectory(prefix='managerc-bench-') as tmp:
        scratch = Path(tmp).absolute()
        if not args.only_ramshackle:
            benchmark('ManagerC', ROOT, scratch / 'ManagerC', args)
        path = args.ramshackle.resolve()
        if not path.is_dir():
            print('Ramshackle: unavailable (not found)')
        else:
            benchmark('Ramshackle', path, scratch / 'Ramshackle', args)


if __name__ == '__main__':
    try:
        main()
    except (OSError, RuntimeError, subprocess.TimeoutExpired) as error:
        raise SystemExit(f'bench: {error}')
