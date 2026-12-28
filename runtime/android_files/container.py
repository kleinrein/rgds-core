#!/usr/bin/env python3
"""Start an Android container on the handheld, fenced in; hidden, it draws on the GPU but never on the panels.

  container.py DIR LIMIT_MB [name=value ...]     DIR holds system.ext4 and data.ext4 (runtime/android.py)
  container.py --inputs                    let the running Android open view.c's touch screen too
  container.py DIR LIMIT_MB --check              only mount the files and load the fences

Fences: memory limit; a cgroup BPF program refuses sysctl writes (Android mounts its own /proc, so a read-only
bind does not hold); another allows only the harmless device nodes, binder and the GPU's render node (no card, no
panels, no sound card; of the input devices only touch and the buttons); its own namespaces, and a network of its own
that reaches the internet but not the handheld (network.py).
"""
import ctypes
import os
import shutil
import struct
import subprocess
import sys

import network

RUN = '/run/android'
# Android's network service ends, and restarts everything else, without these; the container cannot load modules itself
MODULES = (
    'dummy iptable_filter iptable_mangle iptable_nat iptable_raw ipt_REJECT ip6table_filter ip6table_mangle '
    'ip6table_raw ip6t_REJECT xt_MASQUERADE xt_bpf xt_conntrack xt_mark xt_nat xt_owner xt_socket xt_state xt_tcpudp'
).split()
# What a phone has and a game console does not need, hidden from Android. SystemUI has to stay:
# without it no game gets the focus.
HIDDEN = (
    'system/app/BasicDreams system/app/Bluetooth system/app/BluetoothMidiService '
    'system/app/BookmarkProvider system/app/EasterEgg system/app/LiveWallpapersPicker system/app/NfcNci '
    'system/app/PrintRecommendationService system/app/PrintSpooler system/app/SecureElement system/app/SimAppDialog '
    'system/priv-app/BuiltInPrintService system/priv-app/CalendarProvider '
    'system/priv-app/DynamicSystemInstallationService system/priv-app/ManagedProvisioning '
    'system/priv-app/StatementService system/priv-app/Traceur system/product/app/Calendar system/product/app/Camera2 '
    'system/product/app/DeskClock system/product/app/Music system/product/app/PhotoTable system/product/app/QuickSearchBox system/product/priv-app/Contacts'
).split()
libc = ctypes.CDLL(None, use_errno=True)
BPF_SYSCALL, PIVOT_ROOT = 280, 41  # arm64


def check(result, what):
    if result < 0:
        raise OSError(ctypes.get_errno(), what + ': ' + os.strerror(ctypes.get_errno()))
    return result


def mount(source, target, kind=None, flags=0, data=None):
    def text(value):
        return value.encode() if value else None

    check(libc.mount(text(source), text(target), text(kind), ctypes.c_ulong(flags), text(data)), f'mount {target}')


def op(code, dst=0, src=0, off=0, imm=0):
    return struct.pack('<BBhi', code, src << 4 | dst, off, imm)


def attach(cgroup, kind, where, code):
    """Load a cgroup program and attach it; children cannot override it."""
    insns = ctypes.create_string_buffer(code, len(code))
    text = ctypes.create_string_buffer(b'GPL')
    log = ctypes.create_string_buffer(65536)
    attr = struct.pack(
        '<IIQQIIQII16sII', kind,
        len(code) // 8, ctypes.addressof(insns), ctypes.addressof(text), 1, len(log), ctypes.addressof(log), 0, 0, b'',
        0, where
    )
    program = libc.syscall(BPF_SYSCALL, 5, ctypes.create_string_buffer(attr, len(attr)), len(attr))
    if program < 0:
        raise OSError(ctypes.get_errno(), 'bpf load: ' + log.value.decode())
    attr = struct.pack('<IIII', cgroup, program, where, 0)
    check(libc.syscall(BPF_SYSCALL, 8, ctypes.create_string_buffer(attr, 16), 16), 'bpf attach')


def no_sysctl_writes(cgroup):
    """Refuse every write but those Android cannot do without.

    kptr_restrict and mmap_rnd_*bits: its init reboots when it cannot tighten them. net/: its netd sets up eth0 with
    these; in a network namespace of its own a process only finds that namespace's."""
    names = [struct.unpack('<ii', name) for name in (b'kptr_res', b'mmap_rnd')]
    code = op(0xbf, 6, 1) + op(0x61, 2, 1, 0) + op(0x55, 2, off=2, imm=0)  # a read: allowed
    code += op(0xb7, 0, imm=1) + op(0x95)
    code += op(0xb7, 1) + b''.join(op(0x7b, 10, 1, off) for off in (-24, -16, -8))
    code += op(0xbf, 1, 6) + op(0xbf, 2, 10) + op(0x07, 2, imm=-24) + op(0xb7, 3, imm=24) + op(0xb7, 4, imm=0)
    code += op(0x85, imm=101) + op(0x61, 7, 10, -24)  # r7 = the first four letters of its path
    code += op(0x55, 7, off=2, imm=struct.unpack('<i', b'net/')[0]) + op(0xb7, 0, imm=1) + op(0x95)
    code += op(0xbf, 1, 6) + op(0xbf, 2, 10) + op(0x07, 2, imm=-24) + op(0xb7, 3, imm=24) + op(0xb7, 4, imm=1)
    code += op(0x85, imm=101) + op(0x79, 7, 10, -24)  # r7 = the first eight letters of its base name
    for low, high in names:
        code += op(0x18, 1, imm=low) + op(0, imm=high) + op(0x5d, 7, 1, 2) + op(0xb7, 0, imm=1) + op(0x95)
    attach(cgroup, 23, 18, code + op(0xb7, 0, imm=0) + op(0x95))


def only_devices(cgroup, allowed):
    """allowed: (major, minor or None) character devices."""
    code = op(0x61, 2, 1, 0) + op(0x57, 2, imm=0xffff) + op(0x61, 3, 1, 4) + op(0x61, 4, 1, 8)
    code += op(0x15, 2, off=2, imm=2) + op(0xb7, 0, imm=0) + op(0x95)  # not a character device: refused
    for major, minor in allowed:
        if minor is None:
            code += op(0x55, 3, off=2, imm=major)
        else:
            code += op(0x55, 3, off=3, imm=major) + op(0x55, 4, off=2, imm=minor)
        code += op(0xb7, 0, imm=1) + op(0x95)
    attach(cgroup, 15, 6, code + op(0xb7, 0, imm=0) + op(0x95))


def loop(path, target, kind, options):
    if not os.path.ismount(target):
        os.makedirs(target, exist_ok=True)
        subprocess.run(['mount', '-t', kind, '-o', 'loop,' + options, path, target], check=True)
        # read past the card's own cache: it would hold everything a second time, in memory Android needs
        name = os.path.basename(next(line.split()[0] for line in open('/proc/mounts') if line.split()[1] == target))
        with open('/dev/' + name) as disk:
            libc.ioctl(disk.fileno(), 0x4c08, ctypes.c_ulong(1))  # LOOP_SET_DIRECT_IO; without it only slower


def writes(path):
    """Whether this process may open and rewrite a file it can read."""
    try:
        with open(path) as stream:
            value = stream.read()
        with open(path, 'w') as stream:
            stream.write(value)
    except OSError:
        return False
    return True


def inputs():
    """Device numbers of view.c's touch screen and the buttons; runtime/android.py gives Android their nodes."""
    found = []
    for name in os.listdir('/sys/class/input'):
        if not name.startswith('event'):
            continue
        with open(f'/sys/class/input/{name}/device/name') as stream:
            if stream.read().strip() not in ('RG DS touch', 'RG DS pad'):
                continue
        with open(f'/sys/class/input/{name}/dev') as stream:
            found.append(tuple(int(part) for part in stream.read().split(':')))
    return found


def opens(path):
    try:
        os.close(os.open(path, os.O_RDWR))
    except PermissionError:
        return False
    return True


def fence(descriptor):
    with open('/proc/devices') as stream:
        binder = next(int(line.split()[0]) for line in stream if line.split()[1:] == ['binder'])
    only_devices(descriptor, [(1, None), (5, None), (136, None), (binder, None), (10, 229), (226, 128), *inputs()])


def main():
    if sys.argv[1:] == ['--inputs']:
        fence(os.open(RUN + '/cg/android', os.O_RDONLY))
        return
    folder, limit, arguments = sys.argv[1], int(sys.argv[2]), sys.argv[3:]
    os.makedirs(RUN + '/cg', exist_ok=True)
    if not os.path.ismount(RUN + '/cg'):
        mount('cgroup2', RUN + '/cg', 'cgroup2')
    with open(RUN + '/cg/cgroup.subtree_control', 'w') as control:
        control.write('+memory +cpu +pids')
    group = RUN + '/cg/android'
    os.makedirs(group, exist_ok=True)
    for name, value in (('memory.max', limit << 20), ('pids.max', 3000)):
        with open(f'{group}/{name}', 'w') as stream:
            stream.write(str(value))
    if os.path.exists(folder + '/system.squashfs'):
        loop(folder + '/system.squashfs', RUN + '/system', 'squashfs', 'ro')
    else:
        loop(folder + '/system.ext4', RUN + '/system', 'ext4', 'ro')
    loop(folder + '/data.ext4', RUN + '/data', 'ext4', 'noatime')
    # Android's root: the read-only system with a small layer in memory for what it creates at start
    if not os.path.ismount(RUN + '/layer'):
        os.makedirs(RUN + '/layer', exist_ok=True)
        mount('tmpfs', RUN + '/layer', 'tmpfs', data='size=32m,mode=755')
    for name in ('upper', 'work', 'root'):
        os.makedirs(f'{RUN}/layer/{name}', exist_ok=True)
    root = RUN + '/layer/root'
    if not os.path.ismount(root):
        mount(
            'overlay',
            root,
            'overlay',
            data=f'lowerdir={RUN}/system,upperdir={RUN}/layer/upper,workdir={RUN}/layer/work'
        )

    for module in MODULES:
        if not os.path.isdir('/sys/module/' + module):
            subprocess.run(['modprobe', module], check=True)
    for module in ('nfnetlink', 'nfnetlink_log', 'xt_NFLOG', 'xt_policy', 'xt_limit'):
        if not os.path.isdir('/sys/module/' + module):
            # the kernel's own, or tools/android_container/kmods.sh's beside the first trial kernel, which lacked them
            for load in (['modprobe', module], ['insmod', f'{folder}/kmods/{module}.ko']):
                if subprocess.run(load, stderr=subprocess.DEVNULL, check=False).returncode == 0:
                    break
    if not os.path.isdir('/sys/module/nfnetlink_log'):
        raise SystemExit('this kernel has no nfnetlink_log')  # Android's netd ends without it, and everything with netd
    for name in HIDDEN:
        path = os.path.realpath(f'{root}/{name}')
        if not path.startswith(root + '/'):
            raise SystemExit(name + ' leads out of Android')
        if os.path.isdir(path):
            shutil.rmtree(path)  # only in the layer: the system's own files are read-only below it
    # redroid's own input helper, started with the picture stream, needs uinput and restarts zygote when it ends
    with open(root + '/vendor/etc/init/uinputd.rc', 'w'):
        pass
    # sound: src/android/hal.c passes it to the view; the shared output runs at 48 kHz
    shutil.copyfile(
        os.path.dirname(os.path.abspath(__file__)) + '/audio.primary.redroid.so',
        root + '/vendor/lib/hw/audio.primary.redroid.so'
    )
    os.makedirs(root + '/vendor/overlay', exist_ok=True)
    shutil.copyfile(os.path.dirname(os.path.abspath(__file__)) + '/overlay.apk', root + '/vendor/overlay/rgds.apk')
    policy = '/vendor/etc/primary_audio_policy_configuration.xml'
    with open(RUN + '/system' + policy) as stream:
        words = stream.read().replace('samplingRates="44100"', 'samplingRates="48000"')
    with open(root + policy, 'w') as stream:
        stream.write(words)
    cable = None
    if '--check' not in arguments:
        try:
            cable = network.prepare()
        except (OSError, StopIteration, subprocess.SubprocessError) as error:
            print('no network:', repr(error), flush=True)  # most games play without
    descriptor = os.open(group, os.O_RDONLY)
    no_sysctl_writes(descriptor)
    fence(descriptor)
    with open(group + '/cgroup.procs', 'w') as stream:
        stream.write(str(os.getpid()))
    # the fences must hold before anything of Android's runs
    if writes('/proc/sys/vm/overcommit_memory'):
        raise SystemExit('the sysctl fence does not hold')
    if opens('/dev/dri/card0') or opens('/dev/mmcblk1') or not opens('/dev/dri/renderD128'):
        raise SystemExit('the device fence does not hold')
    print('fences hold', flush=True)
    if '--check' in arguments:
        return

    ready, unshared = os.pipe()
    plugger = os.fork() if cable else 0
    if cable and not plugger:  # stays outside to push the cable's other end in
        os.close(unshared)
        os.read(ready, 1)
        os.execvp('ip', ['ip', 'link', 'set', cable, 'netns', str(os.getppid())])
    os.unshare(
        os.CLONE_NEWNS | os.CLONE_NEWUTS | os.CLONE_NEWIPC | os.CLONE_NEWNET | os.CLONE_NEWCGROUP | os.CLONE_NEWPID
    )
    os.close(unshared)
    os.close(ready)
    if cable and os.waitpid(plugger, 0)[1]:
        cable = None
    child = os.fork()
    if child:
        with open(RUN + '/init.pid', 'w') as stream:
            stream.write(str(child))
        os.waitpid(child, 0)
        return
    os.setsid()
    mount(None, '/', flags=0x44000)  # private, recursive
    mount(RUN + '/data', root + '/data', flags=0x1000)
    os.makedirs(RUN + '/ipc', exist_ok=True)  # the picture stream's socket, for view.c on the host's side
    os.chmod(RUN + '/ipc', 0o777)
    os.makedirs(root + '/ipc', exist_ok=True)
    mount(RUN + '/ipc', root + '/ipc', flags=0x1000)
    mount('tmpfs', root + '/dev', 'tmpfs', 2, 'mode=755')
    os.umask(0)
    nodes = (
        ('null', 1, 3), ('zero', 1, 5), ('full', 1, 7), ('random', 1, 8), ('urandom', 1, 9), ('kmsg', 1, 11),
        ('tty', 5, 0), ('fuse', 10, 229), ('dri/renderD128', 226, 128)
    )
    os.makedirs(root + '/dev/dri')
    for name, major, minor in nodes:
        os.mknod(f'{root}/dev/{name}', 0o020666, os.makedev(major, minor))
    os.makedirs(root + '/dev/pts')
    mount('devpts', root + '/dev/pts', 'devpts', data='newinstance,ptmxmode=666,mode=620,gid=5')
    os.symlink('pts/ptmx', root + '/dev/ptmx')
    mount('proc', root + '/proc', 'proc')
    mount('sysfs', root + '/sys', 'sysfs', 1)
    mount('cgroup2', root + '/sys/fs/cgroup', 'cgroup2')
    subprocess.run(['ip', 'link', 'set', 'lo', 'up'], check=True)
    if not os.path.exists(root + '/sys/class/net/dummy0'):
        subprocess.run(['ip', 'link', 'add', 'dummy0', 'type', 'dummy'], check=True)
    if cable:
        network.plug(cable)
    os.makedirs(root + '/.old', exist_ok=True)
    os.chdir(root)
    check(libc.syscall(PIVOT_ROOT, b'.', b'.old'), 'pivot_root')
    os.chdir('/')
    check(libc.umount2(b'/.old', 2), 'umount')
    os.execve(
        '/init',
        [
            '/init',
            'qemu=1',
            'androidboot.hardware=redroid',
            'androidboot.use_memfd=1',
            'androidboot.redroid_gpu_mode=host',
            'androidboot.redroid_gpu_node=/dev/dri/renderD128',
            'androidboot.redroid_fps=60',
            'ro.surface_flinger.max_frame_buffer_acquired_buffers=3',
            # its start waits for an animation to end that is never on a panel
            'ro.config.low_ram=true',
            'debug.sf.nobootanimation=1',
            'androidboot.redroid_net_ndns=1',
            'androidboot.redroid_net_dns1=' + network.HOST,
            *arguments
        ],
        {'PATH': '/system/bin'}
    )


if __name__ == '__main__':
    main()
