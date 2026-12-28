// view.c: both panels while Android runs: its picture on the upper one, without a copy, and the surface to touch it with
// on the lower one (pad.h). Before that, the game's tile and name above, and
// below what goes on, how far it is and two buttons (screens.cpp, in the menu's look).
//   rgds-android-view TOUCH_DEVICE BUTTONS_DEVICE APP DATA NAME     run by runtime/android.py, which talks over stdin and stdout
// Lines it takes (fields between tabs):
//   say TITLE TEXT PERCENT YES NO    percent -1: no bar; an empty YES or NO: no such button
//   stream SOCKET                    show Android's pictures from here on
// and gives: yes, no, close (the pad's cross), ended (Android's side is gone). It leaves at the end of stdin.
//
// redroid's hwcomposer (ro.boot.use_redroid_stream=1) listens on a socket. For each picture it sends the first 64 bytes
// of the buffer's gralloc handle, then its dma-buf in an SCM_RIGHTS message, and waits for 3 bytes. The answer goes out
// as soon as the flip is queued, which needs three buffers (ro.surface_flinger.max_frame_buffer_acquired_buffers=3): the
// one still shown is then never the next one drawn into.
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/timerfd.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>
#include <drm_fourcc.h>
#include <xf86drm.h>
#include <xf86drmMode.h>
#include "buttons.h"
#include "sound.h"

struct gralloc_handle { // libdrm's android/gralloc_handle.h
    int32_t version, fds, ints, prime_fd;
    uint32_t magic, handle_version, width, height, format, usage, stride;
    int32_t owner;
    uint64_t modifier;
};

struct panel {
    uint32_t connector, crtc, plane, mode_blob;
    int index, pending, lit;
};

struct picture {
    uint32_t handle, fb;
};

struct dumb {
    uint32_t fb;
    uint8_t* bytes;
    uint32_t pitch;
};

static volatile sig_atomic_t stop;
static struct panel panels[2]; // DSI-1, DSI-2
static int panel_count, card;
static struct picture pictures[16];
static int picture_count;

static void on_signal(int number) {
    (void)number;
    stop = 1;
}

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

static void flipped(int fd, unsigned sequence, unsigned seconds, unsigned micros, unsigned crtc, void* data) {
    (void)fd, (void)sequence, (void)seconds, (void)micros, (void)data;
    for (int i = 0; i < 2; ++i) {
        if (panels[i].crtc == crtc) {
            panels[i].pending = 0;
        }
    }
}

// A property's id on an object, and its value now
static uint32_t property(uint32_t object, uint32_t type, const char* name, uint64_t* value) {
    drmModeObjectProperties* all = drmModeObjectGetProperties(card, object, type);
    uint32_t id = 0;
    for (uint32_t i = 0; all && !id && i < all->count_props; ++i) {
        drmModePropertyRes* one = drmModeGetProperty(card, all->props[i]);
        if (one && !strcmp(one->name, name)) {
            id = one->prop_id;
            if (value) {
                *value = all->prop_values[i];
            }
        }
        drmModeFreeProperty(one);
    }
    drmModeFreeObjectProperties(all);
    return id;
}

// The nth plane of a kind that the CRTC may use
static uint32_t find_plane(int crtc_index, uint64_t wanted, uint32_t format, int nth) {
    drmModePlaneRes* all = drmModeGetPlaneResources(card);
    uint32_t found = 0;
    for (uint32_t i = 0; all && !found && i < all->count_planes; ++i) {
        drmModePlane* plane = drmModeGetPlane(card, all->planes[i]);
        uint64_t type = 99;
        property(all->planes[i], DRM_MODE_OBJECT_PLANE, "type", &type);
        if (plane && type == wanted && plane->possible_crtcs & 1u << crtc_index) {
            int has = 0;
            for (uint32_t f = 0; f < plane->count_formats; ++f) {
                has |= plane->formats[f] == format;
            }
            if (has && nth-- == 0) {
                found = plane->plane_id;
            }
        }
        drmModeFreePlane(plane);
    }
    drmModeFreePlaneResources(all);
    return found;
}

static int find_panels(void) {
    drmModeRes* res = drmModeGetResources(card);
    uint32_t taken = 0;
    for (int i = 0; res && i < res->count_connectors && panel_count < 2; ++i) {
        drmModeConnector* c = drmModeGetConnector(card, res->connectors[i]);
        if (c && c->connection == DRM_MODE_CONNECTED && c->count_modes) {
            uint32_t mask = 0;
            for (int e = 0; e < c->count_encoders; ++e) {
                drmModeEncoder* encoder = drmModeGetEncoder(card, c->encoders[e]);
                if (encoder) {
                    mask |= encoder->possible_crtcs;
                }
                drmModeFreeEncoder(encoder);
            }
            for (int n = 0; n < res->count_crtcs; ++n) {
                if (!((mask & ~taken) & 1u << n)) {
                    continue;
                }
                taken |= 1u << n;
                struct panel* p = &panels[panel_count++];
                *p = (struct panel){.connector = c->connector_id, .crtc = res->crtcs[n], .index = n};
                p->plane = find_plane(n, DRM_PLANE_TYPE_PRIMARY, DRM_FORMAT_XBGR8888, 0);
                drmModeCreatePropertyBlob(card, &c->modes[0], sizeof(c->modes[0]), &p->mode_blob);
                break;
            }
        }
        drmModeFreeConnector(c);
    }
    drmModeFreeResources(res);
    return panel_count;
}

static int make_dumb(struct dumb* d, int width, int height, uint32_t format) {
    struct drm_mode_create_dumb create = {.width = width, .height = height, .bpp = 32};
    if (drmIoctl(card, DRM_IOCTL_MODE_CREATE_DUMB, &create)) {
        return -1;
    }
    struct drm_mode_map_dumb map = {.handle = create.handle};
    uint32_t handles[4] = {create.handle}, pitches[4] = {create.pitch}, offsets[4] = {0};
    if (drmModeAddFB2(card, width, height, format, handles, pitches, offsets, &d->fb, 0) ||
        drmIoctl(card, DRM_IOCTL_MODE_MAP_DUMB, &map)) {
        return -1;
    }
    d->pitch = create.pitch;
    d->bytes = mmap(NULL, create.size, PROT_READ | PROT_WRITE, MAP_SHARED, card, map.offset);
    return d->bytes == MAP_FAILED ? -1 : 0;
}

// A picture on a plane: fb 0 is none; from its w x h at x, y as wide and tall as to_w, to_h
struct layer {
    uint32_t plane, fb;
    int x, y, w, h, to_w, to_h;
    int alpha; // 0 leaves it alone, else 1 to 65535
};

static void set_plane(drmModeAtomicReq* r, uint32_t crtc, const struct layer* l) {
    static struct {
        uint32_t plane, id[11];
    } known[8];

    static const char* const names[11] = {"FB_ID",  "CRTC_ID", "SRC_X",  "SRC_Y",  "SRC_W", "SRC_H",
                                          "CRTC_X", "CRTC_Y",  "CRTC_W", "CRTC_H", "alpha"};
    int k = 0;
    while (known[k].plane && known[k].plane != l->plane) {
        ++k;
    }
    if (!known[k].plane) {
        known[k].plane = l->plane;
        for (int i = 0; i < 11; ++i) {
            known[k].id[i] = property(l->plane, DRM_MODE_OBJECT_PLANE, names[i], NULL);
        }
    }
    const uint64_t values[10] = {l->fb,
                                 l->fb ? crtc : 0,
                                 0,
                                 0,
                                 (uint64_t)l->w << 16,
                                 (uint64_t)l->h << 16,
                                 (uint64_t)(int64_t)l->x,
                                 (uint64_t)(int64_t)l->y,
                                 l->to_w,
                                 l->to_h};
    for (int i = 0; i < 10; ++i) {
        drmModeAtomicAddProperty(r, l->plane, known[k].id[i], values[i]);
    }
    if (l->alpha && known[k].id[10]) {
        drmModeAtomicAddProperty(r, l->plane, known[k].id[10], l->alpha);
    }
}

// One panel's next picture and what lies over it
static int show(struct panel* p, uint32_t fb, const struct layer* over, int count) {
    drmModeAtomicReq* r = drmModeAtomicAlloc();
    uint32_t flags = DRM_MODE_ATOMIC_NONBLOCK | DRM_MODE_PAGE_FLIP_EVENT;
    if (!p->lit) {
        flags = DRM_MODE_ATOMIC_ALLOW_MODESET; // the first one waits
        drmModeAtomicAddProperty(r, p->connector, property(p->connector, DRM_MODE_OBJECT_CONNECTOR, "CRTC_ID", NULL),
                                 p->crtc);
        drmModeAtomicAddProperty(r, p->crtc, property(p->crtc, DRM_MODE_OBJECT_CRTC, "MODE_ID", NULL), p->mode_blob);
        drmModeAtomicAddProperty(r, p->crtc, property(p->crtc, DRM_MODE_OBJECT_CRTC, "ACTIVE", NULL), 1);
    }
    set_plane(r, p->crtc, &(struct layer){p->plane, fb, 0, 0, W, H, W, H, 0});
    for (int i = 0; i < count; ++i) {
        set_plane(r, p->crtc, &over[i]);
    }
    int failed = drmModeAtomicCommit(card, r, flags, NULL);
    if (failed) {
        static int said;
        if (++said < 6) {
            fprintf(stderr, "panel %d: %s\n", p->index, strerror(errno));
        }
    } else {
        p->pending = p->lit;
        p->lit = 1;
    }
    drmModeAtomicFree(r);
    return failed;
}

// The pointer: a white dot with a dark rim and a soft halo, premultiplied; tighter and bluer while it presses
static void draw_pointer(struct dumb* d, int pressed) {
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 64; ++x) {
            const float r = hypotf(x + .5f - 32, y + .5f - 32), size = pressed ? 9 : 11;
            const float core = fminf(fmaxf(size - r + .5f, 0), 1), rim = fminf(fmaxf(size + 3 - r + .5f, 0), 1);
            const float halo = r < 30 ? (pressed ? .6f : .3f) * (1 - r / 30) * (1 - r / 30) : 0;
            const float a = rim + (1 - rim) * halo;
            const float red = core * (pressed ? 120 : 255) + (1 - rim) * halo * 120;
            const float green = core * (pressed ? 200 : 255) + (1 - rim) * halo * 200;
            const float blue = core * 255 + (1 - rim) * halo * 255;
            ((uint32_t*)(d->bytes + y * d->pitch))[x] =
                (uint32_t)(a * 255) << 24 | (uint32_t)red << 16 | (uint32_t)green << 8 | (uint32_t)blue;
        }
    }
}

static uint32_t framebuffer(int fd, const struct gralloc_handle* g) {
    uint32_t handle;
    if (drmPrimeFDToHandle(card, fd, &handle)) {
        perror("import");
        return 0;
    }
    for (int i = 0; i < picture_count; ++i) {
        if (pictures[i].handle == handle) {
            return pictures[i].fb;
        }
    }
    if (picture_count == 16) {
        return 0;
    }
    uint32_t format = g->format == 5 ? DRM_FORMAT_XRGB8888 : g->format == 4 ? DRM_FORMAT_RGB565 : DRM_FORMAT_XBGR8888;
    uint32_t handles[4] = {handle}, pitches[4] = {g->stride}, offsets[4] = {0}, fb = 0;
    uint64_t modifiers[4] = {g->modifier};
    int plain = g->modifier == DRM_FORMAT_MOD_LINEAR || g->modifier == DRM_FORMAT_MOD_INVALID;
    int failed = plain ? drmModeAddFB2(card, g->width, g->height, format, handles, pitches, offsets, &fb, 0)
                       : drmModeAddFB2WithModifiers(card, g->width, g->height, format, handles, pitches, offsets,
                                                    modifiers, &fb, DRM_MODE_FB_MODIFIERS);
    fprintf(stderr, "buffer %d: %ux%u format %u stride %u modifier %llx: %s\n", picture_count, g->width, g->height,
            g->format, g->stride, (unsigned long long)g->modifier, failed ? strerror(errno) : "ok");
    if (failed) {
        return 0;
    }
    pictures[picture_count++] = (struct picture){handle, fb};
    return fb;
}

static int receive(int stream, struct gralloc_handle* g) {
    char head[64], byte;
    for (size_t got = 0; got < sizeof(head);) {
        ssize_t n = recv(stream, head + got, sizeof(head) - got, 0);
        if (n <= 0) {
            fprintf(stderr, "head %zu of 64: %zd %s\n", got, n, n ? strerror(errno) : "closed");
            return -1;
        }
        got += n;
    }
    memcpy(g, head, sizeof(*g));

    union {
        char bytes[CMSG_SPACE(sizeof(int))];
        struct cmsghdr align;
    } control;
    struct iovec part = {&byte, 1};
    struct msghdr message = {
        .msg_iov = &part, .msg_iovlen = 1, .msg_control = &control, .msg_controllen = sizeof(control)};
    if (recvmsg(stream, &message, MSG_CMSG_CLOEXEC) <= 0) {
        fprintf(stderr, "no handle: %s\n", strerror(errno));
        return -1;
    }
    struct cmsghdr* c = CMSG_FIRSTHDR(&message);
    if (!c || c->cmsg_type != SCM_RIGHTS) {
        fprintf(stderr, "a message without a handle, byte %d\n", byte);
        return -1;
    }
    int fd;
    memcpy(&fd, CMSG_DATA(c), sizeof(fd));
    return fd;
}

static void onto(const struct dumb* panel) { // the canvas, whole
    for (int y = 0; y < H; ++y) {
        memcpy(panel->bytes + y * panel->pitch, canvas + y * W, W * 4);
    }
}

static int connect_stream(const char* path) {
    struct sockaddr_un address = {.sun_family = AF_UNIX};
    snprintf(address.sun_path, sizeof(address.sun_path), "%s", path);
    const int stream = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    struct timeval patience = {3, 0};
    setsockopt(stream, SOL_SOCKET, SO_RCVTIMEO, &patience, sizeof(patience));
    if (connect(stream, (struct sockaddr*)&address, sizeof(address))) {
        perror(path);
        close(stream);
        return -1;
    }
    return stream;
}

static void forget_fingers(struct pad* p) {
    memset(p->now, 0, sizeof(p->now)), memset(p->was, 0, sizeof(p->was));
    for (int i = 0; i < SLOTS; ++i) {
        p->now[i].key = p->was[i].key = -1;
    }
}

static void field(char* to, size_t size, char** from) {
    const char* part = *from ? strsep(from, "\t") : "";
    snprintf(to, size, "%s", part);
}

int main(int argc, char** argv) {
    if (argc != 7) {
        return 2;
    }
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    signal(SIGHUP, on_signal);
    signal(SIGPIPE, SIG_IGN);
    setvbuf(stdout, NULL, _IOLBF, 0);
    static struct pad pad;
    if (pad_open(&pad, argv[1], argv[6])) {
        perror("touch");
        return 1;
    }
    static struct buttons buttons;
    if (buttons_open(&buttons, argv[2])) {
        perror("buttons");
        return 1;
    }
    if (screens_open(argv[3], argv[4])) {
        fprintf(stderr, "no fonts in %s\n", argv[3]);
        return 1;
    }
    char places[256]; // this game's buttons
    snprintf(places, sizeof(places), "%s/android-buttons", argv[4]);
    mkdir(places, 0755);
    snprintf(places, sizeof(places), "%s/android-buttons/%s.txt", argv[4], argv[5]);
    buttons_load(&buttons, places);
    card = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
    for (int i = 0; card >= 0 && i < 30 && drmSetMaster(card); ++i) {
        usleep(100000); // the menu may still be letting go
    }
    if (card < 0 || drmSetMaster(card) || drmSetClientCap(card, DRM_CLIENT_CAP_UNIVERSAL_PLANES, 1) ||
        drmSetClientCap(card, DRM_CLIENT_CAP_ATOMIC, 1)) {
        perror("the panels");
        return 1;
    }
    struct dumb above, below[2], pointers[2];
    if (find_panels() != 2 || make_dumb(&above, W, H, DRM_FORMAT_XRGB8888) ||
        make_dumb(&below[0], W, H, DRM_FORMAT_XRGB8888) || make_dumb(&below[1], W, H, DRM_FORMAT_XRGB8888) ||
        make_dumb(&pointers[0], 64, 64, DRM_FORMAT_ARGB8888) || make_dumb(&pointers[1], 64, 64, DRM_FORMAT_ARGB8888)) {
        fprintf(stderr, "%d panels: %s\n", panel_count, strerror(errno));
        return 1;
    }
    draw_pointer(&pointers[0], 0);
    draw_pointer(&pointers[1], 1);
    struct panel *top = &panels[1], *bottom = &panels[0]; // RG DS OS: DSI-2 is the upper one
    // Over the game: the pointer, or a mark for each of two fingers; over the pad: the game's ghost
    struct layer marks[2] = {{.w = 64, .h = 64, .to_w = 64, .to_h = 64}, {.w = 64, .h = 64, .to_w = 64, .to_h = 64}};
    struct layer copy = {0, 0, VIEW_X, VIEW_Y, W, H, VIEW_W, VIEW_H, 65535};
    copy.plane = find_plane(bottom->index, DRM_PLANE_TYPE_OVERLAY, DRM_FORMAT_XBGR8888, 0);
    marks[0].plane = find_plane(top->index, DRM_PLANE_TYPE_OVERLAY, DRM_FORMAT_ARGB8888, 1);
    marks[1].plane = find_plane(top->index, DRM_PLANE_TYPE_OVERLAY, DRM_FORMAT_ARGB8888, 2);

    int timer = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
    const struct itimerspec sixtieth = {{0, 16666667}, {0, 16666667}};
    timerfd_settime(timer, 0, &sixtieth, NULL);
    drmEventContext context = {.version = 3, .page_flip_handler2 = flipped};

    static struct words say = {.percent = -1};
    char lines[2048];
    size_t held = 0;
    int stream = -1, new_words = 1, pressed = 0, was_down = 0, asked = 0;
    double report = 0, last = 0, longest = 0, began = 0;
    int frames = 0, slow = 0, edited = 0, from = 0, to = H, other_from = 0, other_to = H, back = 0, draw = 1, fresh = 0;
    uint32_t next = 0, shown = 0; // Android's newest picture not yet on its way, and the last that is
    static char path[108];        // Android's socket, once it is on
    double lost = 0, tried = 0;
    fcntl(0, F_SETFL, fcntl(0, F_GETFL) | O_NONBLOCK);
    while (!stop) {
        struct pollfd wait[7] = {
            {card, POLLIN, 0}, {pad.touch, POLLIN, 0},  {timer, POLLIN, 0},    {next ? -1 : stream, POLLIN, 0},
            {0, POLLIN, 0},    {buttons.in, POLLIN, 0}, {pad.above, POLLIN, 0}};
        if (poll(wait, 7, 200) <= 0) {
            continue;
        }
        if (wait[0].revents & POLLIN) {
            drmHandleEvent(card, &context);
        }
        if (wait[4].revents) {
            const ssize_t n = read(0, lines + held, sizeof(lines) - 1 - held);
            if (n == 0) {
                fprintf(stderr, "told to leave\n");
                break;
            }
            if (n > 0) {
                held += n;
            }
            lines[held] = 0;
            for (char* end; (end = strchr(lines, '\n'));) {
                *end = 0;
                char *rest = lines, *verb = strsep(&rest, "\t");
                if (!strcmp(verb, "say") && !*path) {
                    char percent[16];
                    field(say.title, sizeof(say.title), &rest), field(say.text, sizeof(say.text), &rest);
                    field(percent, sizeof(percent), &rest);
                    field(say.yes, sizeof(say.yes), &rest), field(say.no, sizeof(say.no), &rest);
                    say.percent = atoi(percent), new_words = 1, asked = 0;
                } else if (!strcmp(verb, "stream") && rest && !*path) {
                    snprintf(path, sizeof(path), "%s", rest);
                    lost = now();
                    char beside[128];
                    const char* name = strrchr(path, '/');
                    snprintf(beside, sizeof(beside), "%.*s/sound.sock", name ? (int)(name - path) : 0, path);
                    sound_open(beside);
                    forget_fingers(&pad);
                    pad.touched_at = pad.tick + 120, pad.ghost = GHOST; // time to see what the surface is
                    report = (began = now()) + 5;
                }
                held -= end + 1 - lines;
                memmove(lines, end + 1, held + 1);
            }
            if (held == sizeof(lines) - 1) {
                held = 0; // no line is this long
            }
        }
        // Android drops the picture when it is too busy to send it, as it is just after a start: take it up again.
        if (*path && stream < 0 && now() - tried > .25) {
            tried = now();
            stream = connect_stream(path);
            if (stream >= 0) {
                fprintf(stderr, "%.1f s: picture connected\n", now() - began);
                lost = 0;
            } else if (now() - lost > 15) {
                fprintf(stderr, "no picture for 15 s\n");
                break;
            }
        }
        if (!*path) { // words
            int answer = 0;
            struct input_event e;
            while (read(buttons.in, &e, sizeof(e)) == sizeof(e)) {
                if (e.type == EV_KEY && e.value == 1) {
                    answer = e.code == BTN_EAST ? 1 : e.code == BTN_SOUTH ? 2 : answer; // the handheld's A and B
                }
            }
            if (wait[1].revents & POLLIN) {
                pad_read_raw(&pad);
            }
            pad_above(&pad, 0);
            const struct finger* f = &pad.now[0];
            const int here = f->down ? screens_button_at(&say, f->x, f->y) : 0;
            if (f->down && here != pressed) {
                pressed = here, new_words = 1;
            }
            if (!f->down && was_down) {
                answer = pressed ? pressed : answer, pressed = 0, new_words = 1;
            }
            was_down = f->down;
            if (answer && !asked && (answer == 1 ? *say.yes : *say.no)) {
                printf(answer == 1 ? "yes\n" : "no\n");
                asked = 1;
            }
            uint64_t ticks;
            if (wait[2].revents & POLLIN && read(timer, &ticks, sizeof(ticks)) > 0) {
                ++pad.tick;
            }
            if (new_words && !top->pending && !bottom->pending) {
                if (!top->lit) {
                    screens_game(canvas, argv[5]);
                    onto(&above);
                }
                screens_words(canvas, &say, pressed);
                onto(&below[back]);
                show(top, above.fb, NULL, 0);
                show(bottom, below[back].fb, NULL, 0);
                back = !back, new_words = 0;
            }
            continue;
        }
        struct input_event pressed_now;
        while (read(buttons.in, &pressed_now, sizeof(pressed_now)) == sizeof(pressed_now)) {
            buttons_event(&buttons, &pad, &pressed_now);
        }
        if (wait[1].revents & POLLIN && buttons.editing) {
            const struct finger before = pad.now[0];
            pad_read_raw(&pad);
            const struct finger* f = &pad.now[0];
            if (f->down || before.down) {
                buttons_touch(&buttons, &pad, f->down, before.down, f->x, f->y);
            }
            if (!buttons.editing) {
                forget_fingers(&pad);
            }
        } else if (wait[1].revents & POLLIN) {
            pad_read(&pad);
        }
        if (wait[6].revents & POLLIN) {
            pad_above(&pad, !buttons.editing);
        }
        if (pad.buttons) {
            pad.buttons = 0;
            forget_fingers(&pad);
            buttons_edit(&buttons, &pad, 1);
        }
        if (pad.leave) {
            printf("close\n");
            pad.leave = 0;
        }
        if (wait[2].revents & POLLIN) {
            uint64_t ticks = 0;
            if (read(timer, &ticks, sizeof(ticks)) < 0) {
                ticks = 0;
            }
            for (; ticks && ticks < 1000; --ticks) {
                pad_tick(&pad);
                buttons_tick(&buttons, &pad);
            }
            if (buttons.editing) {
                pad.ghost = GHOST_EDIT;
            }
            draw = draw || buttons.changed || pad.moved || pad.lead >= 0 || pad.trails || pad.tick - pad.ripple_at < 28;
            if (draw && !fresh && !bottom->pending) {
                if (buttons.editing) {
                    screens_buttons(canvas, buttons.spots, buttons.chosen);
                    from = 0, to = H, edited = 1;
                } else {
                    if (edited) {
                        memcpy(canvas, base, sizeof(canvas));
                    }
                    pad_draw(&pad, &from, &to);
                    if (edited) {
                        from = 0, to = H, edited = 0;
                    }
                }
                buttons.changed = 0;
                const int a = from < other_from ? from : other_from, b = to > other_to ? to : other_to;
                static int whole = 2; // the words were in both buffers
                const int first = whole > 0 ? 0 : a, end = whole > 0 ? H : b;
                whole -= whole > 0;
                for (int y = first; y < end; ++y) {
                    memcpy(below[back].bytes + y * below[back].pitch, canvas + y * W, W * 4);
                }
                other_from = from, other_to = to;
                draw = 0, fresh = 1;
            }
        }
        if (!next && wait[3].revents) {
            struct gralloc_handle g;
            int fd = receive(stream, &g);
            if (fd < 0) {
                fprintf(stderr, "%.1f s: the picture stopped\n", now() - began);
                close(stream);
                stream = -1, lost = now();
                continue;
            }
            next = framebuffer(fd, &g);
            close(fd);
            if (!next) {
                send(stream, "ok", 3, MSG_NOSIGNAL); // a lost connection shows at the next read
            }
        }
        struct layer over[2] = {marks[0], marks[1]};
        over[0].fb = over[1].fb = 0;
        if (buttons.editing) {
        } else if (pad.direct) {
            for (int i = 0, n = 0; i < SLOTS && n < 2; ++i) {
                if (pad.now[i].down && pad.now[i].key < 0) {
                    over[n].fb = pointers[1].fb;
                    over[n].x = (int)view_x(pad.now[i].x) - 32, over[n++].y = (int)view_y(pad.now[i].y) - 32;
                }
            }
        } else if (pad.tick - pad.seen_at <= 240) {
            over[0].fb = pointers[pad.out_down].fb, over[0].x = (int)pad.px - 32, over[0].y = (int)pad.py - 32;
        }
        const int marks_moved = memcmp(over, marks, sizeof(marks)) != 0;
        // The lower panel: the surface when it was drawn anew, the ghost with each picture. Both panels take a picture
        // together, so a buffer Android is told it may have is on neither.
        const int ghost = pad.ghost > .004f, both = (ghost || copy.fb) && next;
        if (!bottom->pending && (both ? !top->pending : fresh)) {
            copy.fb = ghost ? (next ? next : shown) : 0;
            copy.alpha = 1 + (int)(65534 * pad.ghost);
            if (!show(bottom, below[fresh ? back : !back].fb, &copy, 1) && fresh) {
                back = !back, fresh = 0;
            }
        } else if (both) {
            continue;
        }
        // Marks that move while the game draws go with its next picture, never in that one's way.
        if (!top->pending && (next || (marks_moved && shown && now() - last > .03))) {
            const uint32_t fb = next ? next : shown;
            show(top, fb, over, 2);
            shown = fb;
            memcpy(marks, over, sizeof(marks));
            if (next) {
                next = 0;
                send(stream, "ok", 3, MSG_NOSIGNAL);
                const double t = now(), gap = last ? t - last : 0;
                if (!last) {
                    fprintf(stderr, "%.1f s: the first picture\n", t - began);
                }
                last = t, ++frames;
                if (gap > longest) {
                    longest = gap;
                }
                if (gap > .025) {
                    ++slow;
                }
            }
        }
        if (now() >= report) {
            fprintf(stderr, "%5.1f fps, longest %.0f ms, over 25 ms: %d of %d\n", frames / 5.0, longest * 1000, slow,
                    frames);
            frames = slow = 0, longest = 0, report += 5;
        }
    }
    if (*path && !stop) {
        printf("ended\n");
    }
    all_up(&pad);
    buttons_release(&buttons, &pad);
    if (top->pending || bottom->pending) {
        drmHandleEvent(card, &context);
    }
    drmModeAtomicReq* r = drmModeAtomicAlloc(); // the menu does not know these planes: leave them off, and opaque
    marks[0].fb = marks[1].fb = copy.fb = 0, copy.alpha = 65535;
    set_plane(r, top->crtc, &marks[0]);
    set_plane(r, top->crtc, &marks[1]);
    set_plane(r, bottom->crtc, &copy);
    drmModeAtomicCommit(card, r, 0, NULL);
    return 0;
}
