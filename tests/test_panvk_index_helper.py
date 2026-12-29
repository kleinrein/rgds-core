"""PanVK's index helper with tools/engine_patches applied, compiled for the build machine and compared with a
plain loop: the index search visits every index of a draw once and finds its lowest and highest value, and a draw
whose indices are all restart markers gets a vertex count of zero. Needs the Mesa archive that
tools/build_panvk_rgds_os.py downloads; skipped when it is not there."""
from pathlib import Path
import subprocess
import sys
import tarfile
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import build_panvk_rgds_os as panvk  # noqa: E402

HELPER = 'src/panfrost/libpan/draw_helper.cl'
SEARCH = 'KERNEL(64)\npanlib_draw_index_minmax_search_helper'
ACCESS = 'indices[start + base_idx + i]'

# What the OpenCL C of the helper needs to compile as C. Lanes run one after another, so the atomics are plain
# updates. observe() counts every index the search reads.
PREFIX = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
typedef struct { uint32_t firstIndex, indexCount; } VkDrawIndexedIndirectCommand;
struct { unsigned x; } cl_global_id, cl_local_id, cl_group_id;
typedef uint32_t atomic_uint;
#define global
#define KERNEL(x) static void
#define min(a, b) ((a) < (b) ? (a) : (b))
#define max(a, b) ((a) > (b) ? (a) : (b))
#define MIN2 min
#define atomic_fetch_min(p, v) (*(p) = min(*(p), v))
#define atomic_fetch_max(p, v) (*(p) = max(*(p), v))
#define GROUP 65536u /* indices covered by one workgroup of 64 lanes */
static unsigned count, first, seen[4 * GROUP];
static uint32_t storage[4 * GROUP];
static unsigned observe(unsigned i) {
    assert(i >= first && i - first < count);
    seen[i]++;
    return i;
}
"""

MAIN = r"""
/* Run every lane of enough workgroups, plus spare ones, over indices made by value(); compare with a loop. */
static void search(unsigned size_log2, bool restart, unsigned n, unsigned start, unsigned (*value)(unsigned, unsigned)) {
    unsigned top = (1ull << (8u << size_log2)) - 1, low = top, high = 0, want_low = top, want_high = 0;
    count = n;
    first = start;
    memset(seen, 0, sizeof seen);
    for (unsigned i = 0; i < n; i++) {
        unsigned v = value(i, top);
        memcpy((uint8_t *)storage + ((start + i) << size_log2), &v, 1u << size_log2);
        if (!restart || v != top) {
            want_low = min(want_low, v);
            want_high = max(want_high, v);
        }
    }
    VkDrawIndexedIndirectCommand cmd = {start, n};
    for (unsigned lane = 0; lane < 64 * (2 + (n + GROUP - 1) / GROUP); lane++) {
        cl_global_id.x = lane;
        cl_group_id.x = lane / 64;
        cl_local_id.x = lane % 64;
        panlib_draw_index_minmax_search_helper((uint8_t *)storage, &cmd, &low, &high, size_log2, restart);
    }
    for (unsigned i = 0; i < n; i++)
        assert(seen[start + i] == 1);
    assert(low == want_low && high == want_high);
    assert(vertex_range_of(low, high) == (want_low > want_high ? 0 : want_high - want_low + 1));
}
static unsigned mixed(unsigned i, unsigned top) { return i % 17 == 0 ? top : (i * 1973 + 11) & top; }
static unsigned all_top(unsigned i, unsigned top) { return top; }
static unsigned below_top(unsigned i, unsigned top) { return top - 1 - (i & 1); }
int main(void) {
    /* Around one lane, the 64 lanes, the 16,384-index switch between the two partitions, and one workgroup */
    const unsigned counts[] = {0, 1, 2, 3, 31, 63, 64, 65, 1023, 1024, 1025, 5556, 16383, 16384, 16385, 32768,
                               GROUP - 1, GROUP, GROUP + 1, GROUP + 2, 2 * GROUP + 1};
    for (unsigned size_log2 = 0; size_log2 <= 2; size_log2++) {
        unsigned top = (1ull << (8u << size_log2)) - 1;
        for (unsigned restart = 0; restart < 2; restart++) {
            for (unsigned c = 0; c < sizeof counts / sizeof counts[0]; c++) {
                search(size_log2, restart, counts[c], c % 11, mixed);
                search(size_log2, restart, counts[c], c % 11, all_top);
                search(size_log2, restart, counts[c], c % 11, below_top);
            }
        }
        /* Nothing but restart markers: no vertices. The same values with restart off: one vertex. */
        assert(vertex_range_of(top, 0) == 0);
        assert(vertex_range_of(top, top) == 1);
        assert(vertex_range_of(5, 7) == 3);
    }
    return 0;
}
"""


class PanvkIndexHelperTests(unittest.TestCase):
    def test_new_patches_follow_the_direct_indexed_patch(self):
        self.assertEqual(
            [p.name for p in panvk.PATCHES],
            ['panvk-direct-indexed.patch', 'panvk-empty-index-range.patch', 'panvk-short-indices.patch']
        )
        for patch in panvk.PATCHES:
            self.assertTrue(patch.is_file(), patch)

    def test_patched_helper_against_a_plain_loop(self):
        if not panvk.TARBALL.is_file():
            self.skipTest(f'{panvk.TARBALL} is not there; tools/build_panvk_rgds_os.py downloads it')
        with tempfile.TemporaryDirectory() as work:
            source = Path(work) / panvk.MESA
            with tarfile.open(panvk.TARBALL) as archive:
                wanted = (panvk.MESA + '/meson.build', panvk.MESA + '/src/panfrost/')
                members = [m for m in archive if m.name.startswith(wanted)]
                archive.extractall(work, members, filter='data')
            panvk.apply_patches(source)
            panvk.apply_patches(source)  # a second pass finds everything applied
            helper = (source / HELPER).read_text()

            # A draw with no vertices is dropped before its jobs are written.
            self.assertIn('bool is_null_job = draw->vertex_range == 0 || draw->instance.count == 0;', helper)
            start = helper.index('   const uint32_t vertex_range =')
            expression = helper[start:helper.index(';', start) + 1]
            vertex_range = (
                'static unsigned vertex_range_of(unsigned min_vertex, unsigned max_vertex) {\n' + expression +
                '\n   return vertex_range;\n}\n'
            )

            start = helper.index(SEARCH)
            search = helper[start:helper.index('\n}', start) + 2]
            self.assertEqual(search.count(ACCESS), 1)
            search = search.replace(ACCESS, 'indices[observe(start + base_idx + i)]')

            code = Path(work) / 'helper.c'
            code.write_text(PREFIX + vertex_range + search + MAIN)
            subprocess.run(['cc', '-O2', '-Wall', '-Werror', code, '-o', Path(work) / 'helper'], check=True)
            subprocess.run([Path(work) / 'helper'], check=True)


if __name__ == '__main__':
    unittest.main()
