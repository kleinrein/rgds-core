#!/usr/bin/env python3
"""On the handheld, beside container.py: inside.py COMMAND...   run a command in the running Android
inside.py --stop       stop Android and unmount everything
inside.py --network    follow the handheld to the network it is on now
inside.py --memory     what it uses"""
import ctypes
import os
import subprocess
import sys
import time

import network

RUN = '/run/android'
GROUP = RUN + '/cg/android'
libc = ctypes.CDLL(None, use_errno=True)


def tree():
    return [folder for folder, _, _ in os.walk(GROUP, topdown=False)]


def stop():
    if os.path.isdir(GROUP):
        with open(GROUP + '/cgroup.kill', 'w') as stream:
            stream.write('1')
        for _ in range(50):
            with open(GROUP + '/cgroup.events') as stream:
                if 'populated 0' in stream.read():
                    break
            time.sleep(.1)
        for folder in tree():
            os.rmdir(folder)
    for name in ('layer/root', 'layer', 'data', 'system'):
        if os.path.ismount(f'{RUN}/{name}'):
            subprocess.run(['umount', f'{RUN}/{name}'], check=True)
    network.close()
    print('stopped')


def memory():
    with open(GROUP + '/memory.stat') as stream:
        stat = dict(line.split() for line in stream)
    read = lambda name: open(f'{GROUP}/{name}').read().strip()  # noqa: E731
    print(
        f'total {int(read("memory.current")) >> 20} MB, peak {int(read("memory.peak")) >> 20};',
        ' '.join(f'{name} {int(stat[name]) >> 20}' for name in ('anon', 'file', 'kernel', 'shmem')), '; swap',
        int(read('memory.swap.current')) >> 20, ';',
        read('memory.events').replace('\n', ' ')
    )
    with open('/proc/meminfo') as stream:
        print(next(line for line in stream if 'MemAvailable' in line).strip(), 'on the handheld')


def inside(command):
    with open(RUN + '/init.pid') as stream:
        init = stream.read()
    spaces = [os.open(f'/proc/{init}/ns/{name}', os.O_RDONLY) for name in ('uts', 'ipc', 'net', 'pid', 'mnt')]
    with open(GROUP + '/cgroup.procs', 'w') as stream:  # the same fences as Android itself
        stream.write(str(os.getpid()))
    for space in spaces:
        os.setns(space)
    child = os.fork()
    if not child:
        os.chdir('/')
        os.execve(
            '/system/bin/sh', ['sh', '-c', command], {
                'PATH': '/system/bin:/vendor/bin',
                'ANDROID_ROOT': '/system',
                'ANDROID_DATA': '/data'
            }
        )
    sys.exit(os.waitstatus_to_exitcode(os.waitpid(child, 0)[1]))


if sys.argv[1:] == ['--stop']:
    stop()
elif sys.argv[1:] == ['--network']:
    network.refresh()
elif sys.argv[1:] == ['--memory']:
    memory()
else:
    inside(' '.join(sys.argv[1:]))
