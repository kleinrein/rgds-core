// rgds_keyboard.h without the engine: what the launcher is told, and what the game hears back.
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <signal.h>
#include <spawn.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

typedef uint32_t u32;
#define SWKBD_MAX_HINT_TEXT_LEN 64

typedef struct {
    int num_buttons_m1, valid_input, password_mode;
    uint16_t max_text_len;
} SwkbdState;

typedef struct {
    SwkbdState request;
} E3DS;

static struct {
    bool needs_swkbd;
    E3DS system;
} ctremu;

static const char* first = "";
static char heard[1024];
static int answers, cancels;

static const SwkbdState* swkbd_state(E3DS* s) {
    return &s->request;
}

static void swkbd_initial_text(E3DS* s, char* out, size_t size, u32 limit) {
    (void)s, (void)limit;
    snprintf(out, size, "%s", first);
}

static void swkbd_hint(E3DS* s, char* out, size_t size) {
    (void)s;
    snprintf(out, size, "Your name");
}

static void swkbd_resp(E3DS* s, char* text) {
    (void)s;
    snprintf(heard, sizeof heard, "%s", text);
    answers++;
    ctremu.needs_swkbd = false;
}

static void swkbd_cancel(E3DS* s) {
    (void)s;
    cancels++;
    ctremu.needs_swkbd = false;
}

#include "rgds_keyboard.h"

static void put(const char* path, const char* text) {
    FILE* f = fopen(path, "w");
    assert(f);
    fputs(text, f);
    fclose(f);
}

static const char* get(const char* path) {
    static char text[4096];
    FILE* f = fopen(path, "r");
    text[f ? fread(text, 1, sizeof text - 1, f) : 0] = 0;
    if (f) {
        fclose(f);
    }
    return text;
}

static void ask(const char* does, const char* answer) {
    put("do", does);
    put("answer", answer);
    unlink("typed");
    ctremu.needs_swkbd = true;
}

static void finish(void) {
    for (int i = 0; ctremu.needs_swkbd && i < 2000; i++) {
        assert(keyboard_tick(false));
        usleep(5000);
    }
    assert(!ctremu.needs_swkbd && !kb.pid && !atomic_load(&kb.visible));
}

static void wait_typed(void) {
    for (int i = 0; access("typed", F_OK) && i < 2000; i++) {
        usleep(5000);
    }
    assert(!access("typed", F_OK));
}

int main(void) {
    SwkbdState* request = &ctremu.system.request;
    setenv("RGDS_VOLUME_DATA", "data", 1);
    setenv("LD_LIBRARY_PATH", "/engine/lib", 1);

    // no launcher named: nothing happens, as in a bare engine
    ctremu.needs_swkbd = true;
    assert(!keyboard_tick(false) && !cancels);
    kb.app = "app";
    ctremu.needs_swkbd = false;
    assert(!keyboard_tick(false) && !kb.pid);

#ifdef __linux__
    // as the engine's emulation thread: on one processor, with files open
    cpu_set_t one;
    CPU_ZERO(&one);
    CPU_SET(0, &one);
    assert(!sched_setaffinity(0, sizeof one, &one));
    int left_open = open("do", O_RDWR | O_CREAT, 0600);
    assert(left_open > 2);
#endif

    // an answer, from the game's own starting text
    *request = (SwkbdState){.num_buttons_m1 = 1, .valid_input = 1, .max_text_len = 10};
    first = "Zo\u00e9";
    ask("answer", "Mario");
    finish();
    assert(answers == 1 && !strcmp(heard, "Mario") && !strcmp(get("seen"), "Zo\u00e9"));
    const char* args = get("args");
    assert(strstr(args, "\n10\n1\n0\n") && strstr(args, "--keyboard-hint\nYour name\n"));
    assert(!strstr(args, "--keyboard-must-answer") && !strstr(args, "LD_LIBRARY_PATH"));
    assert(access(kb.reply, F_OK) && access(kb.draft, F_OK));

#ifdef __linux__
    cpu_set_t after;
    assert(!sched_getaffinity(0, sizeof after, &after) && CPU_EQUAL(&one, &after));
    assert(atoi(get("cpus")) == sysconf(_SC_NPROCESSORS_ONLN));
    assert(!*get("files") && fcntl(left_open, F_GETFD) >= 0);
#endif

    // 256 letters of three bytes each come back whole
    char longest[256 * 3 + 1] = "";
    for (int i = 0; i < 256; i++) {
        memcpy(longest + i * 3, "\u3042", 4);
    }
    ask("answer", longest);
    finish();
    assert(answers == 2 && !strcmp(heard, longest));

    // cancelled, and a launcher that failed, are both the game's Cancel; one button means no cancelling
    ask("cancel", "");
    finish();
    request->num_buttons_m1 = 0;
    ask("crash", "Mario");
    finish();
    assert(answers == 2 && cancels == 2 && strstr(get("args"), "--keyboard-must-answer"));

    // the game menu closes it, and it is back with what was typed; the game hears nothing meanwhile
    ask("type", "");
    assert(keyboard_tick(false));
    wait_typed();
    assert(!strcmp(get("seen"), "Zo\u00e9"));
    assert(!keyboard_tick(true) && !kb.pid && !atomic_load(&kb.visible) && ctremu.needs_swkbd);
    assert(!keyboard_tick(true));
    put("do", "answer");
    put("answer", "half a name");
    finish();
    assert(!strcmp(get("seen"), "half a na") && answers == 3 && cancels == 2);

    // another state loaded over it: its own request starts from its own text, or there is none
    ask("type", "");
    assert(keyboard_tick(false));
    wait_typed();
    keyboard_reset();
    put("do", "answer");
    finish();
    assert(!strcmp(get("seen"), "Zo\u00e9") && answers == 4);
    ask("type", "");
    assert(keyboard_tick(false));
    keyboard_reset();
    ctremu.needs_swkbd = false;
    assert(!keyboard_tick(false) && !kb.pid && answers == 4 && cancels == 2);

    // nothing to start: the game is told, not left waiting
    kb.app = "nowhere";
    ask("answer", "");
    for (int i = 0; ctremu.needs_swkbd && i < 2000; i++) {
        keyboard_tick(false);
        usleep(1000);
    }
    assert(cancels == 3);

    // leaving with it open takes the process and the files along
    kb.app = "app";
    ask("type", "");
    assert(keyboard_tick(false));
    wait_typed();
    pid_t child = kb.pid;
    char dir[64];
    strcpy(dir, kb.dir);
    keyboard_close();
    assert(kill(child, 0) && access(dir, F_OK));
    puts("keyboard ok");
}
