#!/bin/sh
# On the handheld, beside rgds-launcher, rgds-run, session, locales and rt (the release's runtime with ours over it):
# menu_trial.sh on|off     RG DS Core with the Android shelf, by bind mounts: a restart of the handheld undoes it
D=$(cd "$(dirname "$0")" && pwd); A=/usr/share/rgds/releases/$(cat /usr/share/rgds/active)
# our files over the release's fail its check, and a slot on trial then restarts the handheld (usr/libexec/rgds/trial)
[ "$(/usr/libexec/rgds/trial status)" = none ] || { echo "the new slot is not accepted yet: wait a minute"; exit 1; }
pidof rgds-play ctremu armsx2 rgds-experimental-vulkan rgds-experimental > /dev/null && { echo "a game is running"; exit 1; }
for h in /run/rgds-hold /run/rgds/*-hold; do [ -e "$h" ] && { echo "$h: the panels are taken"; exit 1; }; done
for f in "$A/bin/rgds-launcher" "$A/bin/rgds-run" "$A/runtime" "$A/assets/locales" /usr/libexec/rgds/session; do
    while mountpoint -q "$f" || grep -q " $f " /proc/mounts; do umount -l "$f" || exit 1; done
done
if [ "$1" = on ]; then
    mount --bind "$D/rgds-launcher" "$A/bin/rgds-launcher" && mount --bind "$D/rgds-run" "$A/bin/rgds-run" &&
        mount --bind "$D/rt" "$A/runtime" && mount --bind "$D/session" /usr/libexec/rgds/session &&
        mount --bind "$D/locales" "$A/assets/locales" || exit 1
fi
old=$(pidof rgds-launcher); kill "$old"
for i in $(seq 30); do n=$(pidof rgds-launcher); [ -n "$n" ] && [ "$n" != "$old" ] && break; sleep 0.5; done
echo "menu $n"
