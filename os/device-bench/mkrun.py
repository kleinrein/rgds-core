import json, shlex, sys

p = json.load(sys.stdin)
cmd = [a for a in p["command"] if a != "--no-autoload"]
env = p["env"]
for k in ("SSH_CLIENT", "SSH_CONNECTION", "SSH_PUBKEYINFO", "PWD"):
    env.pop(k, None)
envs = " ".join(shlex.quote(f"{k}={v}") for k, v in env.items())
print("#!/bin/sh")
print(f"cd {shlex.quote(p['cwd'])}")
print(f"exec env -i {envs} \"$@\" {' '.join(shlex.quote(a) for a in cmd)} $EXTRA_ARGS")
