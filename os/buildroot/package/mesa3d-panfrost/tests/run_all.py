#!/usr/bin/env python3
"""Run every driver test in this folder with the optimisations on, with each switched off, and with both
switched off. The two debug variables and PAN_TILER_HIERARCHY_MASK are taken out of the inherited environment
first, so each setting is exactly what its label says and the driver selects its own tiler levels. Qualifies a driver only on a Mali Bifrost GPU with Panfrost: elsewhere the
driver-log checks are skipped and the run is a smoke test of the programs themselves. See README.md.

usage: python3 run_all.py [thread rounds, default 20]"""
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
TESTS = (
    'ubo_push_uploads.py', 'ubo_push_late_start.py', 'bifrost_late_opts.py', 'buffer_ranges.py',
    'tiler_sparse_passes.py', 'ubo_push_two_writers.py', 'ubo_push_threads.py'
)
SWITCHES = ('PAN_MESA_DEBUG', 'BIFROST_MESA_DEBUG')
CLEARED = SWITCHES + ('PAN_TILER_HIERARCHY_MASK',)
SETTINGS = (
    {}, {
        'PAN_MESA_DEBUG': 'noubopush'
    }, {
        'BIFROST_MESA_DEBUG': 'nolateopt'
    }, {
        'PAN_MESA_DEBUG': 'noubopush',
        'BIFROST_MESA_DEBUG': 'nolateopt'
    }
)


def environment(setting):
    base = {name: value for name, value in os.environ.items() if name not in CLEARED}
    return dict(base, **setting)


def main():
    rounds = sys.argv[1] if len(sys.argv) > 1 else '20'
    failed = skipped = 0
    renderers, drivers = set(), set()
    for setting in SETTINGS:
        label = ' '.join('%s=%s' % item for item in setting.items()) or 'default'
        for test in TESTS:
            command = [sys.executable, os.path.join(HERE, test)] + ([rounds] if 'threads' in test else [])
            done = subprocess.run(command, env=environment(setting), capture_output=True, text=True)
            lines = done.stdout.strip().splitlines()
            print('%-28s %-52s %s' % (test, label, lines[-1] if lines else 'no output'), flush=True)
            renderers.update(line[9:] for line in lines if line.startswith('RENDERER '))
            drivers.update(line[7:] for line in lines if line.startswith('DRIVER '))
            skips = [line for line in lines if line.startswith('SKIP')]
            skipped += len(skips)
            if skips:
                print('\n'.join('    ' + line for line in skips), flush=True)
            if done.returncode:
                failed += 1
                shown = [line for line in lines[:-1] if line.startswith(('FAIL', 'RESULT FAIL'))]
                print('\n'.join('    ' + line for line in shown), done.stderr[-2000:], flush=True)
    renderer = ', '.join(sorted(renderers)) or 'unknown'
    device = drivers == {'Bifrost Panfrost'}
    print('RENDERER', renderer, flush=True)
    print('SKIPPED', skipped, 'checks', flush=True)
    if failed:
        verdict = 'FAIL'
    elif device and not skipped:
        verdict = 'PASS'
    elif device:
        verdict = 'PASS with skipped checks'
    else:
        verdict = 'PASS as a smoke test only: not a Bifrost Panfrost driver'
    print('ALL', verdict, flush=True)
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
