#!/usr/bin/env python3
"""Internet for the Android container (container.py): a virtual cable, and the handheld translating its addresses.

Android sees a wired network, eth0, whose settings its own ipconfigstore reads at start. Its name server is the
handheld's end of the cable, which hands every question to the server the handheld uses at the moment, so a new Wi-Fi
network needs no restart: runtime/android.py's keeper calls follow(). Nothing in Android reaches the handheld itself (file
sharing, SSH): the filter table drops it. The image has no iptables, so the two tables are written here.
"""
import ctypes
import ipaddress
import os
import socket
import struct
import subprocess

RUN = '/run/android'
CABLE = 'rgds-android'
HOST, GUEST, BITS = '10.213.64.1', '10.213.64.2', 30
CONF = '/proc/sys/net/ipv4/conf/{}/forwarding'
# <linux/netfilter_ipv4/ip_tables.h>
IPT_SO_SET_REPLACE = IPT_SO_GET_INFO = 64
PREROUTING, INPUT, FORWARD, OUTPUT, POSTROUTING = range(5)
DROP, ACCEPT = -1, -2
libc = ctypes.CDLL(None, use_errno=True)


def entry(target, source=None, to=None, inside=None, outside=None):
    """struct ipt_entry with one target; source and to: address or network; inside, outside: interface."""
    addresses, masks = b'', b''
    for value in (source, to):
        network = ipaddress.ip_network(value or '0.0.0.0/0')
        addresses += network.network_address.packed
        masks += network.netmask.packed
    names = b''.join((name or '').encode().ljust(16, b'\0') for name in (inside, outside))
    name_masks = b''.join((b'\xff' * (len(name) + 1) if name else b'').ljust(16, b'\0') for name in (inside, outside))
    head = addresses + masks + names + name_masks + struct.pack('<HBB', 0, 0, 0)
    return head + struct.pack('<IHHIQQ', 0, 112, 112 + len(target), 0, 0, 0) + target


def verdict(value):
    return struct.pack('<H29sBiI', 40, b'', 0, value, 0)


def translate(kind, address=None):
    """MASQUERADE, or DNAT to an address: one nf_nat_ipv4_range."""
    packed = ipaddress.ip_address(address).packed if address else bytes(4)
    return struct.pack('<H29sBII4s4sHHI', 56, kind, 0, 1, 1 if address else 0, packed, packed, 0, 0, 0)


def table(name, chains):
    """What iptables-restore would send: chains is {hook: [entry, ...]}, each ending in ACCEPT."""
    entries, starts, ends = b'', [0] * 5, [0] * 5
    count = 0
    for hook in sorted(chains):
        starts[hook] = len(entries)
        for rule in chains[hook]:
            entries += rule
        ends[hook] = len(entries)
        entries += entry(verdict(ACCEPT))
        count += len(chains[hook]) + 1
    entries += entry(struct.pack('<H29sB30s2x', 64, b'ERROR', 0, b'ERROR'))
    hooks = sum(1 << hook for hook in chains)
    return name.encode().ljust(32, b'\0'), hooks, count + 1, starts, ends, entries


def tables(server):
    """No packet reaches the handheld but what it hands on; the server's answers come back as the cable's end."""
    cable = f'{ipaddress.ip_network(HOST + "/" + str(BITS), strict=False)}'
    return (
        table('filter', {
            INPUT: [entry(verdict(DROP), inside=CABLE)],
            FORWARD: [],
            OUTPUT: []
        }),
        table(
            'nat', {
                PREROUTING: [entry(translate(b'DNAT', server), to=HOST, inside=CABLE)],
                INPUT: [],
                OUTPUT: [],
                POSTROUTING: [entry(translate(b'MASQUERADE'), source=cable)]
            }
        ),
    )


def replace(kernel, built):
    name, hooks, count, starts, ends, entries = built
    # the C library's own call: Python's getsockopt cannot say which table it asks about
    info, size = ctypes.create_string_buffer(name, 84), ctypes.c_uint32(84)
    if libc.getsockopt(kernel.fileno(), 0, IPT_SO_GET_INFO, info, ctypes.byref(size)):
        raise OSError(ctypes.get_errno(), 'table ' + name.rstrip(b'\0').decode())
    old = struct.unpack('<I', info.raw[76:80])[0]
    counters = ctypes.create_string_buffer(16 * old)  # the kernel returns the old table's counts here
    head = name + struct.pack('<III5I5IIQ', hooks, count, len(entries), *starts, *ends, old, ctypes.addressof(counters))
    kernel.setsockopt(socket.IPPROTO_IP, IPT_SO_SET_REPLACE, head + entries)


def name_server(text):
    """The first IPv4 server of a resolv.conf; the handheld's own is written by its DHCP client."""
    for line in text.splitlines():
        words = line.split('#')[0].split()
        if len(words) > 1 and words[0] == 'nameserver':
            try:
                address = ipaddress.IPv4Address(words[1])
            except ValueError:
                continue
            if not address.is_loopback and not address.is_unspecified:
                return str(address)
    return None


def uplink(text):
    """The interface of the best default route in /proc/net/route."""
    routes = [line.split() for line in text.splitlines()[1:]]
    routes = [(int(r[6]), r[0]) for r in routes if len(r) > 7 and r[1] == r[7] == '00000000' and int(r[3], 16) & 1]
    return min(routes)[1] if routes else None


def read(path):
    try:
        with open(path) as stream:
            return stream.read()
    except OSError:
        return ''


def forward(name, on):
    if os.path.exists(CONF.format(name)):
        with open(CONF.format(name), 'w') as stream:
            stream.write('1' if on else '0')


def close():
    """Android has stopped: the handheld passes nothing on any more."""
    for name in read(RUN + '/uplinks').split():
        forward(name, False)
    if os.path.exists(RUN + '/uplinks'):
        os.unlink(RUN + '/uplinks')


def refresh():
    """Follow the handheld to the network it is on now. Without one Android keeps its cable and reaches nothing."""
    if not os.path.isdir('/sys/class/net/' + CABLE):
        return
    server = name_server(read('/etc/resolv.conf'))
    with socket.socket(socket.AF_INET, socket.SOCK_RAW, socket.IPPROTO_RAW) as kernel:
        for built in tables(server or HOST):
            replace(kernel, built)
    name, known = uplink(read('/proc/net/route')), read(RUN + '/uplinks').split()
    if name and read(CONF.format(name)).strip() == '0':  # else on already: ours, or somebody's who needs it
        if name not in known:
            with open(RUN + '/uplinks', 'a') as stream:
                stream.write(name + '\n')
        forward(name, True)


def follow(known=None):
    """refresh() if the handheld changed networks, or its Wi-Fi driver was loaded anew after a sleep; call it with
    what it returned last time."""
    name = uplink(read('/proc/net/route'))
    now = name_server(read('/etc/resolv.conf')), name
    if name and (now != known or read(CONF.format(name)).strip() == '0'):
        refresh()
        return now
    return known


def prepare():
    """The handheld's end, before container.py's fences; returns the other end's name for plug()."""
    ip = lambda *words: subprocess.run(['ip', *words], check=True)  # noqa: E731
    if not os.path.isdir('/sys/module/veth'):
        subprocess.run(['modprobe', 'veth'], check=True)
    if os.path.isdir('/sys/class/net/' + CABLE):
        ip('link', 'del', CABLE)
    ip('link', 'add', CABLE, 'type', 'veth')
    other = read(f'/sys/class/net/{CABLE}/iflink').strip()
    other = next(n for n in os.listdir('/sys/class/net') if read(f'/sys/class/net/{n}/ifindex').strip() == other)
    with open(f'/proc/sys/net/ipv6/conf/{CABLE}/disable_ipv6', 'w') as stream:
        stream.write('1')
    ip('addr', 'add', f'{HOST}/{BITS}', 'dev', CABLE)
    ip('link', 'set', CABLE, 'up')
    forward(CABLE, True)
    refresh()
    return other


def plug(other):
    """Android's end, from inside its own namespaces before its init runs."""
    for words in (
        ('link', 'set', other, 'name', 'eth0'), ('addr', 'add', f'{GUEST}/{BITS}', 'dev', 'eth0'),
        ('link', 'set', 'eth0', 'up'), ('route', 'add', 'default', 'via', HOST)
    ):
        subprocess.run(['ip', *words], check=True)
