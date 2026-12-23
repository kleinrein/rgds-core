#!/bin/sh
# Updates, extra content and mods in the 3DS engine, with files the test makes itself: no game data, SDL or GPU.
# test_content.sh PATCHED_CHECKOUT [BASE_CHECKOUT]: with the second, a plain game must also load, open its files and be
# answered exactly as in the engine from before rgds-content.patch.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
src=$(cd "${1:?provide a Tanuki3DS-rgds checkout with rgds-content.patch}/src" && pwd)
base=${2:+$(cd "$2/src" && pwd)}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir "$work/include" "$work/files"
# what the tested files need of the machine; the rest of 3ds.h wants the renderer
cat > "$work/include/3ds.h" <<'END'
#pragma once
#include "kernel/kernel.h"
#include "kernel/loader.h"
#include "kernel/memory.h"
#include "services/fs.h"
typedef struct _3DS {
    u8* virtmem;
    u8* physmem;
    int gpu;
    struct { KObject* handles[HANDLE_MAX]; } process;
    struct { FSData fs; } services;
    RomImage romimage;
} E3DS;
void gpu_invalidate_range(int* gpu, u32 paddr, u32 size);
END
cat > "$work/include/emulator.h" <<'END'
#pragma once
#include "3ds.h"
typedef struct { char* romfilenoext; int region; } EmulatorState;
extern EmulatorState ctremu;
END
# the service files the engine carries are not looked at here
for file in mii badwords countrylist; do printf x > "$work/files/$file.app.romfs"; done
if ! printf '#include <xxh3.h>\n' | ${CC:-clang} ${CFLAGS:-} -E -x c - > /dev/null 2>&1; then
    # any hash will do to tell two programs apart
    cat > "$work/include/xxh3.h" <<'END'
#pragma once
#include <stdlib.h>
typedef struct { unsigned long long h; } XXH3_state_t;
#define XXH3_createState() ((XXH3_state_t*) malloc(sizeof(XXH3_state_t)))
#define XXH3_freeState free
#define XXH3_64bits_reset(s) ((s)->h = 0xcbf29ce484222325)
#define XXH3_64bits_digest(s) ((s)->h)
static inline void XXH3_64bits_update(XXH3_state_t* s, const void* p, size_t n) {
    for (const unsigned char* b = p; n--; b++) s->h = (s->h ^ *b) * 0x100000001b3;
}
END
fi
build() { # SOURCES_DIR OUTPUT [FILE...]
    dir=$1; out=$2; shift 2
    # shellcheck disable=SC2086
    ${CC:-clang} -std=gnu2x -O1 -g -fsanitize=address,undefined -fno-sanitize=alignment -fno-sanitize-recover=undefined \
        -D_GNU_SOURCE -DFASTMEM -Wall -Wno-format -Wno-unused-value -Wno-c23-extensions --embed-dir="$work/files" \
        -I"$work/include" -I"$dir" ${CFLAGS:-} "$@" "$here/test_content.c" "$dir/kernel/loader.c" "$dir/services/fs.c" \
        "$dir/services/am.c" "$dir/unicode.c" -o "$out"
}
build "$src" "$work/check" "$src/kernel/content.c" "$src/kernel/romfs.c"
cd "$work"
# the test does not free what it makes; the engine must
printf 'leak:^put$\nleak:^read_file$\n' > leaks
export LSAN_OPTIONS=suppressions=leaks:print_suppressions=0
# the engine's own notes go to the same place as the answers
./check > said 2> why || { grep -v '^.\[' said; tail -40 why; exit 1; }
grep -v '^.\[' said
# the content file as the runtime writes it, not as this test thinks it does
python3 - "$here/../../runtime" > runtime.tsv <<'END'
import sys
sys.path.insert(0, sys.argv[1])
from pathlib import Path
import ctr_content as content
title = 0x0004000000030700
chosen = content.Set(content.read_cia(Path('update.cia').absolute()), [content.read_cia(Path('extra.cia').absolute())],
                     [content.read_mod(Path('mods/art').absolute(), title)])
sys.stdout.buffer.write(content.text(chosen, title))
END
./check start plain.3ds runtime.tsv > said 2>&1 || { cat said; exit 1; }
echo "the runtime's content file is understood"
[ -z "${KEEP:-}" ] || cp check "$KEEP" # for test_content_states.sh
if [ -n "$base" ]; then
    build "$base" "$work/before" -DBEFORE
    for game in plain.3ds packed.3ds bare.cxi; do
        ./check plain "$game" > now.txt
        ./before plain "$game" > then.txt
        cmp now.txt then.txt
        echo "$game: $(wc -l < now.txt | tr -d ' ') answers as before"
    done
fi
