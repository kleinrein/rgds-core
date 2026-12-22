// Run through test_fsconst.sh. Rewrites the constants of random generated shaders, then puts the
// original names back from the slot table: the result has to be the generated text again.
#include <assert.h>
#include <ctype.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "video/shadergen_fs.h"

bool g_infologs;
static const char* const axis[] = {".x", ".y", ".z", ".w"};

// The name the generator uses for one register read, swizzle included.
static void original(char* out, int vec, const char* swizzle) {
    const int light = offsetof(FragUniforms, light) / 16;
    const int stride = sizeof(((FragUniforms*) 0)->light[0]) / 16;
    int comp = -1;
    for (int i = 0; i < 4; i++) if (!strcmp(swizzle, axis[i])) comp = i;
    if (vec < 6) sprintf(out, "tev_color[%d]", vec);
    else if (vec == 6) strcpy(out, "tev_buffer_color");
    else if (vec < 9) {
        static const char* const names[] = {"ampl", "phase", "freq"};
        assert(comp >= 0 && comp < 3);
        sprintf(out, "noise%c.%s", vec == 7 ? 'U' : 'V', names[comp]);
    } else if (vec < light + 8 * stride) {
        static const char* const names[] = {"specular0", "specular1", "diffuse", "ambient", "vec", "spotdir"};
        int field = (vec - light) % stride;
        const char* name = field < 6 ? names[field] : comp ? "attn_scale" : "attn_bias";
        assert(field < 6 || comp == 0 || comp == 1);
        assert(field >= 5 || !strcmp(swizzle, ".xyz"));
        sprintf(out, "light[%d].%s", (vec - light) / stride, name);
    } else if (vec == offsetof(FragUniforms, ambient_color) / 16) strcpy(out, "ambient_color");
    else if (vec == offsetof(FragUniforms, fog_color) / 16) strcpy(out, "fog_color");
    else {
        static const char* const names[] = {"shadowMax", "shadowRamp", "shadowBias", "alpharef"};
        assert(comp >= 0);
        strcpy(out, names[comp]);
    }
}

static int check(FragConfig* cfg) {
    char* src = shader_gen_fs(cfg, false);
    FsConst fc;
    char* text = shader_fs_constants(src, &fc);
    assert(text && !strstr(text, "FragUniforms"));
    char decl[40] = "";
    if (fc.n) sprintf(decl, "uniform vec4 fsc[%d];", fc.n);
    const char* block = strstr(src, "layout (std140) uniform FragUniforms {");
    const char* body = strstr(block, "};") + 2;
    assert(!strncmp(text, src, block - src));
    const char* c = text + (block - src);
    assert(!strncmp(c, decl, strlen(decl)));
    c += strlen(decl);
    int reads = 0;
    while (*c) {
        if (strncmp(c, "fsc[", 4)) {
            assert(*c++ == *body++);
            continue;
        }
        char* after;
        int slot = strtol(c + 4, &after, 10);
        assert(slot < fc.n && *after == ']');
        c = after + 1;
        char name[40], swizzle[8] = "";
        int vec = fc.from[slot];
        // whole vec4s keep whatever swizzle the generator wrote itself
        const int light = offsetof(FragUniforms, light) / 16, fields = vec - light;
        bool whole = vec < 7 || (fields >= 0 && fields < 56 && fields % 7 == 5) ||
                     vec == offsetof(FragUniforms, fog_color) / 16;
        if (!whole) {
            int n = 1;
            while (isalpha((u8) c[n])) n++;
            memcpy(swizzle, c, n);
            c += n;
        }
        original(name, vec, swizzle);
        assert(!strncmp(body, name, strlen(name)));
        body += strlen(name);
        reads++;
    }
    assert(!*body);
    free(src);
    free(text);
    return reads;
}

int main(void) {
    static const int sources[] = {0, 1, 2, 3, 4, 5, 6, 13, 14, 15};
    long reads = 0;
    srand(7);
    const int count = 20000;
    for (int k = 0; k < count; k++) {
        FragConfig cfg = {};
        for (int i = 0; i < 6; i++) {
            for (int a = 0; a < 2; a++) {
                int* s = a ? &cfg.tev[i].a.src0 : &cfg.tev[i].rgb.src0;
                for (int j = 0; j < 3; j++) {
                    s[2 * j] = sources[rand() % 10];
                    s[2 * j + 1] = rand() % (a ? 8 : 14);
                }
                s[6] = rand() % 10;
            }
            cfg.tev[i].rgb.scale = 1 << rand() % 3;
            cfg.tev[i].a.scale = 1 << rand() % 3;
        }
        cfg.tev_buffer.w = rand();
        cfg.texconfig.w = rand();
        cfg.proctex.w = rand();
        cfg.tex0type = rand() % 5;
        cfg.shadowPerspective = rand() % 2;
        cfg.lightDisable = rand() % 4 == 0;
        cfg.numlights = 1 + rand() % 8;
        cfg.lightPerm = 0x76543210;
        for (int i = 0; i < 8; i++) cfg.light[i].config.w = rand();
        cfg.lconfig0.w = rand();
        cfg.lconfig0.lightenv &= 7; // the generator's table has eight modes
        cfg.lconfig1.w = rand();
        cfg.llutAbs = rand();
        cfg.llutSel = rand();
        cfg.llutScale = rand();
        cfg.alphatest = rand() % 2;
        cfg.alphafunc = rand() % 8;
        reads += check(&cfg);
    }
    // The stand-in shader reads its configuration from blocks and is left alone.
    FsConst fc;
    char* uber = shader_gen_uber_fs();
    assert(!shader_fs_constants(uber, &fc));
    assert(!shader_fs_constants("void main() {}", &fc));
    free(uber);
    printf("%d shaders, %ld constant reads match\n", count, reads);
}
