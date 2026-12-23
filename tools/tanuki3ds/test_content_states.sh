#!/bin/sh
# Save points with and without content, in whole engines without a panel or a GPU: a small game written here runs, is
# saved, loaded and asked what it still reads. Linux on ARM64 with clang-19, lld-19, libzstd and Mesa's software renderer.
# test_content_states.sh PATCHED_CHECKOUT ENGINE BASE_ENGINE: ENGINE is built from the checkout, BASE_ENGINE without
# rgds-content.patch. Both find SDL3 in LD_LIBRARY_PATH, or where build-tanuki.sh puts it.
set -eu
export LD_LIBRARY_PATH="${LD_LIBRARY_PATH:-$HOME/3ds-spike/sdl3/lib}"
here=$(cd "$(dirname "$0")" && pwd)
src=$(cd "$1" && pwd)
engine=$(realpath "$2")
before=$(realpath "$3")
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"

cat > game.c <<'END'
// Opens its own files, the update's and extra content once, then reads from them again and again and writes what it
// found into its save. The open files must survive a save point.
typedef unsigned u32;
typedef unsigned long long u64;
static u32* cmd(void) {
    char* tls;
    __asm__("mrc p15, 0, %0, c13, c0, 3" : "=r"(tls));
    return (u32*) (tls + 0x80);
}
static void sleep_ns(u32 ns) {
    register u32 lo __asm__("r0") = ns;
    register u32 hi __asm__("r1") = 0;
    __asm__ volatile("svc 0x0a" : "+r"(lo), "+r"(hi) : : "r2", "r3", "r12", "lr", "memory");
}
static u32 connect(const char* name) {
    register u32 r0 __asm__("r0") = 0;
    register u32 r1 __asm__("r1") = (u32) name;
    __asm__ volatile("svc 0x2d" : "+r"(r0), "+r"(r1) : : "r2", "r3", "r12", "lr", "memory");
    return r1;
}
static void keep_thread(void) { // as games do; a thread without a handle of its own is not in a state
    register u32 r0 __asm__("r0") = 0;
    register u32 r1 __asm__("r1") = 0xffff8000;
    __asm__ volatile("svc 0x27" : "+r"(r0), "+r"(r1) : : "r2", "r3", "r12", "lr", "memory");
}
static void fresh_memory(u32 size) {
    register u32 r0 __asm__("r0") = 3;
    register u32 r1 __asm__("r1") = 0x08000000;
    register u32 r2 __asm__("r2") = 0;
    register u32 r3 __asm__("r3") = size;
    register u32 r4 __asm__("r4") = 3;
    __asm__ volatile("svc 0x01" : "+r"(r0), "+r"(r1), "+r"(r2), "+r"(r3), "+r"(r4) : : "r12", "lr", "memory");
}
static void send(u32 handle) {
    register u32 r0 __asm__("r0") = handle;
    __asm__ volatile("svc 0x32" : "+r"(r0) : : "r1", "r2", "r3", "r12", "lr", "memory");
}
static u32 fs;
static u32 open_file(u32 archive, u32 atype, const void* apath, u32 asize, u32 type, const void* path, u32 size,
                     u32 flags) {
    u32* c = cmd();
    c[0] = 0x08030204;
    c[1] = 0, c[2] = archive, c[3] = atype, c[4] = asize, c[5] = type, c[6] = size, c[7] = flags, c[8] = 0;
    c[9] = 0, c[10] = (u32) apath, c[11] = 0, c[12] = (u32) path;
    send(fs);
    return c[1] ? 0 : c[3];
}
static u32 transfer(u32 file, u32 command, u32 at, void* data, u32 size) {
    u32* c = cmd();
    c[0] = command << 16;
    c[1] = at, c[2] = 0, c[3] = size;
    if (command == 0x0803) c[4] = 0, c[6] = (u32) data;
    else c[5] = (u32) data;
    send(file);
    return c[2];
}
static struct {
    u32 version, count, open;
    char own[16], patch[16], extra[16];
    u32 dirty; // pages that were not empty when their turn came
} found = {VERSION};
static u32 file[3], save;
static const char port[] = "srv:", empty[] = "";
void main(void) {
    keep_thread();
    u32 srv = connect(port);
    u32* c = cmd();
    c[0] = 0x00050100;
    c[1] = 0x553a7366, c[2] = 0x00524553, c[3] = 7, c[4] = 0; // fs:USER
    send(srv);
    fs = c[3];
    static const u32 own[5] = {0}, patch[5] = {5}, content[5] = {0, 9, 0};
    static const u32 title[4] = {0x00030701, 0x0004008c, 1, 0};
    file[0] = open_file(3, 1, empty, 1, 2, own, 20, 1);
    file[1] = open_file(3, 1, empty, 1, 2, patch, 20, 1);
    file[2] = open_file(0x2345678a, 2, title, 16, 2, content, 20, 1);
    c = cmd();
    c[0] = 0x080f0000;
    send(fs);
    save = open_file(4, 1, empty, 1, 3, "/found", 7, 7);
    fresh_memory(4 << 20);
    found.open = !!file[0] + !!file[1] + !!file[2];
    for (;;) {
        char* to[3] = {found.own, found.patch, found.extra};
        for (int i = 0; i < 3; i++) {
            u32 head[10], at = 0;
            if (!file[i]) continue;
            // the first file in the table: where it is, and what is there
            transfer(file[i], 0x0802, 0, head, sizeof head);
            transfer(file[i], 0x0802, head[7] + 8, &at, 4);
            transfer(file[i], 0x0802, head[9] + at, to[i], 15);
        }
        u32* page = (u32*) (0x08000000 + (found.count & 1023) * 4096);
        if (*page) found.dirty++;
        *page = 1;
        found.count++;
        transfer(save, 0x0803, 0, &found, sizeof found);
        sleep_ns(20000000);
    }
}
END
cat > game.ld <<'END'
SECTIONS {
    . = 0x100000; .text : { *(.start) *(.text*) }
    . = 0x102000; .rodata : { *(.rodata*) }
    . = 0x103000; .data : { *(.data*) *(.bss*) . = 0x104234; }
    /DISCARD/ : { *(.ARM*) *(.comment) }
}
END
printf '.section .start, "ax"\n.arm\n.global _start\n_start: bl main\n' > start.s
for version in 1 2; do
    clang-19 --target=armv6k-none-eabi -marm -mfloat-abi=soft -Os -ffreestanding -fno-builtin -DVERSION=$version \
        -Wno-main -fuse-ld=lld-19 -nostdlib -Wl,-T,game.ld start.s game.c -o game$version.elf
    llvm-objcopy-19 -O binary game$version.elf game$version.bin
done
CC=clang-19 KEEP="$work/check" sh "$here/test_content.sh" "$src"
ASAN_OPTIONS=detect_leaks=0 ./check games game1.bin game2.bin > /dev/null

header() { printf 'rgds-content\t1\ntitle\t0004000000030700\nid\t%s\n' "$1"; }
line() { # KIND [TITLE] VERSION FILE: an update's title is the game's
    file=$(eval "echo \${$#}")
    printf '%s\t' "$1" "$2"
    [ $# = 3 ] || printf '%s\t' "$3"
    printf '%s\t%s\n' "$(stat -c %s "$file")" "$work/$file"
}
update=$(line update 1040 update.cia)
extra=$(line extra 0004008C00030701 16 extra.cia)
mkdir -p mods/art/romfs mods/other/romfs
echo "from the mod, every time" > mods/art/romfs/zero
echo "from another mod" > mods/other/romfs/zero
{ header 1; echo "$update"; } > update.tsv
{ header plain; echo "$extra"; } > extra.tsv
{ header 2; echo "$update"; echo "$extra"; printf 'mod\tart\t%s\n' "$work/mods/art"; } > all.tsv
{ header 3; echo "$update"; printf 'mod\tart\t%s\n' "$work/mods/art"; } > less.tsv
{ header 4; echo "$update"; echo "$extra"; printf 'mod\tother\t%s\n' "$work/mods/other"; } > other.tsv
{ header 5; printf 'mod\tgone\t%s\n' "$work/mods/gone"; } > gone.tsv

for name in now then; do
    mkdir $name
    touch $name/portable.txt
done
cp "$engine" now/ctremu
cp "$before" then/ctremu

# state-diff.py calls zstd, which would stumble over what follows the frame in a state with content
mkdir bin
cat > bin/zstd <<'END'
#!/usr/bin/env python3
import ctypes, sys
z = ctypes.CDLL('libzstd.so.1')
for name in ('ZSTD_findFrameCompressedSize', 'ZSTD_decompress'):
    getattr(z, name).restype = ctypes.c_size_t
data = sys.stdin.buffer.read()
size = z.ZSTD_findFrameCompressedSize(data, ctypes.c_size_t(len(data)))
out = ctypes.create_string_buffer(256 << 20)
n = z.ZSTD_decompress(out, ctypes.c_size_t(len(out)), data, ctypes.c_size_t(size))
if z.ZSTD_isError(ctypes.c_size_t(n)):
    sys.exit(1)
sys.stdout.buffer.write(memoryview(out)[:n])
END
chmod +x bin/zstd
export PATH="$work/bin:$PATH"

# play now|then STATE CONTENT|- load|new COMMAND [VAR=VAL...]: the game runs for a while; COMMAND goes to its control file
play() {
    dir=$1; state=$2; content=$3; load=$4; send=$5; shift 5
    : > control; : > control.result
    saved="$dir/3ds/savedata/Base  Game"
    rm -rf "$saved"
    # a save point has the save open: the file is there, empty, so that what it holds later is new
    [ "$load" = new ] || { mkdir -p "$saved"; : > "$saved/found"; }
    [ "$content" = - ] || set -- "$@" RGDS_CTR_CONTENT="$work/$content"
    [ "$load" = new ] || set -- "$@" RGDS_NATIVE_AUTOLOAD=1
    env SDL_VIDEODRIVER=offscreen SDL_AUDIODRIVER=dummy SPIKE_NOGUI=1 RGDS_CORE=rgds-play RGDS_AUTOSAVE=0 \
        RGDS_CONTROL_FILE="$work/control" RGDS_AUTOSTATE_FILE="$work/$state" "$@" \
        timeout 120 "$dir/ctremu" "$work/plain.3ds" > log.txt 2>&1 &
    pid=$!
    n=0
    until [ -s "$saved/found" ] || ! kill -0 $pid 2> /dev/null || [ $n -gt 200 ]; do sleep 0.1; n=$((n+1)); done
    sleep "${LONGER:-1.5}"
    before_send=$(od -An -tu4 -j 4 -N 4 "$saved/found" 2> /dev/null | tr -d ' ')
    if [ "$send" != - ]; then
        echo "test-$$-$send $send" > control.new
        mv control.new control
        n=0
        until grep -q "^state=" control.result || ! kill -0 $pid 2> /dev/null || [ $n -gt 300 ]; do sleep 0.1; n=$((n+1)); done
    fi
    # how much of the console's memory the system has had to give, in MiB
    for fd in /proc/"$(pgrep -P $pid ctremu || echo none)"/fd/*; do
        case "$(readlink "$fd" || true)" in *.3dsram*) taken=$(($(stat -Lc %b "$fd") / 2048)) ;; esac
    done
    [ "$load$send" != newload ] || sleep 1
    kill -TERM $pid 2> /dev/null || true
    code=0
    wait $pid || code=$?
    cp "$saved/found" found.bin 2> /dev/null || : > found.bin
}
field() { od -An -tu4 -j "$1" -N 4 found.bin | tr -d ' '; }
text() { dd if=found.bin bs=1 skip="$1" count=15 2> /dev/null | tr -d '\0'; }
checks=0
is() { checks=$((checks+1)); [ "$2" = "$3" ] || { grep -v '^spike\|^worker\|FPS' log.txt; echo "$1: $2, not $3"; exit 1; }; }
unchanged() { is "$1 kept as it was" "$(stat -c '%s %Y' "$1") $(sha256sum < "$1")" "$2"; is "nothing beside it" "$(ls | grep -c refused || true)" 0; }
picture() { echo "$(stat -c '%s %Y' "$1") $(sha256sum < "$1")"; }

# a plain save point: the same format and content whichever engine writes it, and each loads the other's
play then before.dss - new save
is answer "$(sed -n 's/^state=//p' control.result)" saved
play now after.dss - new save
is answer "$(sed -n 's/^state=//p' control.result)" saved
is "program" "$(field 0)" 1
is "own file" "$(text 12)" "the first file"
is "memory the game never touched stays free" "$([ "$taken" -lt 40 ] && echo yes || echo "$taken MiB")" yes
is version "$(od -An -tu4 -j 8 -N 4 after.dss | tr -d ' ')" "$(od -An -tu4 -j 8 -N 4 before.dss | tr -d ' ')"
is "no trailer" "$(tail -c 8 after.dss | grep -c T3DSCONT || true)" 0
for state in before.dss after.dss; do
    for dir in now then; do
        play $dir $state - load - RGDS_STATE_AGAIN="$work/again-$dir"
        is "$dir loads $state" "$(grep -c 'state at start read in .*: 1' log.txt)" 1
        [ $dir = then ] || is "and after a load" "$([ "$taken" -lt 40 ] && echo yes || echo "$taken MiB")" yes
        is "$dir plays on" "$([ "$(field 4)" -gt 20 ] && echo yes)" yes
        python3 "$here/state-diff.py" $state again-$dir > diff.txt || { cat diff.txt; exit 1; }
        checks=$((checks+1))
    done
    is "both engines write $state the same" "$(cmp again-now again-then && echo yes)" yes
done

# back in time within one session: pages the game has filled since are empty again
play now early.dss - new save
early=$before_send
LONGER=5 play now early.dss - new load
is answer "$(sed -n 's/^state=//p' control.result)" loaded
is "went back" "$([ "$before_send" -gt $((early + 100)) ] && [ "$(field 4)" -lt "$before_send" ] && echo yes)" yes
is "pages empty again" "$(field 60)" 0

# at a scale that is not whole the pictures have another version, which a state with content carries inside
play then quarter.dss - new save RGDS_3DS_SCALE=1.5
play now quarter.dss - load - RGDS_3DS_SCALE=1.5
is "loads version 3" "$(grep -c 'state at start read in .*: 1' log.txt)" 1
play now quarter-all.dss all.tsv new save RGDS_3DS_SCALE=1.5
is version "$(od -An -tu4 -j 8 -N 4 quarter-all.dss | tr -d ' ')" 4
play now quarter-all.dss all.tsv load -
is "loads version 4 with fractions" "$(grep -c 'state at start read in .*: 1' log.txt)" 1

# with everything on: the open files read the same after a load, and the content file goes with the state
play now all.dss all.tsv new save
is answer "$(sed -n 's/^state=//p' control.result)" saved
is program "$(field 0)" 2
is "own file" "$(text 12)" "from the mod, e"
is "update's file" "$(text 28)" "only in the upd"
is "extra content" "$(text 44)" "one more level"
is version "$(od -An -tu4 -j 8 -N 4 all.dss | tr -d ' ')" 4
size=$(stat -c %s all.tsv)
is trailer "$(tail -c 8 all.dss)" T3DSCONT
is length "$(tail -c 12 all.dss | od -An -tu4 -N 4 | tr -d ' ')" "$size"
tail -c $((size + 12)) all.dss | head -c "$size" | cmp - all.tsv
kept=$(picture all.dss)
play now all.dss all.tsv load - RGDS_STATE_AGAIN="$work/again-now"
is loads "$(grep -c 'state at start read in .*: 1' log.txt)" 1
is "own file" "$(text 12)" "from the mod, e"
is "update's file" "$(text 28)" "only in the upd"
is "extra content" "$(text 44)" "one more level"
python3 "$here/state-diff.py" all.dss again-now > diff.txt || { cat diff.txt; exit 1; }
is "read and written again" "$(tail -c $((size + 12)) again-now | sha256sum)" "$(tail -c $((size + 12)) all.dss | sha256sum)"

# refused: the file stays what and where it was, and the game starts from the beginning
for with in - update.tsv less.tsv other.tsv extra.tsv; do
    play now all.dss $with load -
    is "$with refused" "$(grep -c 'was made with other content' log.txt)" 1
    is "$with not loaded" "$(grep -c 'state at start read in .*: 0' log.txt)" 1
    unchanged all.dss "$kept"
done
kept=$(picture before.dss)
for with in update.tsv all.tsv; do
    play now before.dss $with load -
    is "plain refused with $with" "$(grep -c 'was made with other content' log.txt)" 1
    unchanged before.dss "$kept"
    play now before.dss $with new load
    is "answer in the game" "$(sed -n 's/^state=//p' control.result)" load-content
    unchanged before.dss "$kept"
done

# the first save after such a start goes in its place, and leaves it beside
cp all.dss lost.dss
play now lost.dss update.tsv load save
is answer "$(sed -n 's/^state=//p' control.result)" saved
is "the refused one is kept" "$(cmp all.dss lost.dss.content && echo yes)" yes
is "the new one is another" "$(cmp -s all.dss lost.dss || echo yes)" yes
play now lost.dss update.tsv load -
is "and loads" "$(grep -c 'state at start read in .*: 1' log.txt)" 1

# extra content alone changes nothing a save point depends on, until it is open in one and gone
play now before.dss extra.tsv load -
is "plain with extra content" "$(grep -c 'state at start read in .*: 1' log.txt)" 1
play now extra.dss extra.tsv new save
is "extra content" "$(text 44)" "one more level"
is version "$(od -An -tu4 -j 8 -N 4 extra.dss | tr -d ' ')" 4
kept=$(picture extra.dss)
play now extra.dss - load -
is "open extra content gone" "$(grep -c 'was made with other content' log.txt)" 1
unchanged extra.dss "$kept"

# a version from a later engine is put aside, as ever
cp all.dss later.dss
printf '\005' | dd of=later.dss bs=1 seek=8 conv=notrunc 2> /dev/null
play now later.dss all.tsv load -
is "later version not loaded" "$(grep -c 'state at start read in .*: 0' log.txt)" 1
is "later version put aside" "$([ -e later.dss ] || find . -name 'later.dss?*' | wc -l | tr -d ' ')" 1

# a mod that is not there: no start, and a code of its own
play now none.dss gone.tsv new -
is "exit code" $code 4
is "says why" "$(grep -c '^rgds content: ' log.txt)" 1
echo "$checks checks of save points"
