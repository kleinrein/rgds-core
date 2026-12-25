#!/bin/sh
# The software keyboard's life beside the engine, from the engine's own file in the patch: a script plays the launcher.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
awk '/^diff --git / { on = index($0, " b/src/rgds_keyboard.h") } on && /^\+/ && !/^\+\+\+ / { print substr($0, 2) }' \
    "$here/rgds-keyboard.patch" > rgds_keyboard.h
mkdir -p app/bin tmp
cat > app/bin/rgds-launcher <<'LAUNCHER'
#!/bin/sh
# --game-keyboard FRAME REPLY LIMIT RULE MASKED PARENT ...; the test's file "do" says what the player does
printf '%s\n' "$@" > args
cat "$3.draft" > seen
if [ -d /proc/self ]; then
    nproc > cpus
    for n in 3 4 5 6 7 8 9; do [ ! -e /proc/$$/fd/$n ] || readlink /proc/$$/fd/$n; done | grep -v "/rgds-launcher$" > files
fi
[ -z "${LD_LIBRARY_PATH-}" ] || echo "LD_LIBRARY_PATH" >> args
case $(cat do) in
    answer) cat answer > "$3" ;;
    cancel) ;;
    crash) cat answer > "$3"; exit 1 ;;
    type) printf 'half a na' > "$3.draft"; : > typed; exec sleep 30 ;;
esac
LAUNCHER
chmod +x app/bin/rgds-launcher
${CC:-clang} -std=gnu2x -D_GNU_SOURCE -DKEYBOARD_TMP='"tmp"' -Wall -Wextra -Wno-format-truncation \
    -Wno-unknown-warning-option -O1 -g ${CFLAGS:-} -I. "$here/test_keyboard.c" -o check
./check
