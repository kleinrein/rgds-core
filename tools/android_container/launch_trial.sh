#!/bin/sh
# On the handheld: launch_trial.sh APK [SECONDS]   start an .apk as the menu would, with a test profile, then give the
# panels back. session_hold.sh lies beside it.
D=$(cd "$(dirname "$0")" && pwd); A=/usr/share/rgds/releases/$(cat /usr/share/rgds/active)
sh "$D/session_hold.sh" on || exit 1
trap 'sh "$D/session_hold.sh" off' EXIT
trap 'exit 1' INT TERM HUP
mkdir -p "$D/userdata"
while read -r line; do export "${line?}"; done < /run/rgds/dsab/launcher.env
"$A/bin/rgds-run" launch --app "$A" --data "$D/userdata" --core portmaster --rom "$1" & run=$!
( sleep "${2:-60}"; kill $run 2> /dev/null ) &
wait $run; echo "rgds-run left with $?"
