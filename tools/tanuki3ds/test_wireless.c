// Minimal kernel fixture. Both consoles run the service from the ARM build.
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef struct {
    u32 command, paramsize_normal;
} IPCHeader;
typedef struct {
    u32 hdr, signals;
} KEvent;
typedef struct {
    u32 tls;
    bool awake;
} KThread;
typedef struct E3DS E3DS;
typedef void (*SchedulerCallback)(E3DS*, KThread*);
typedef struct {
    SchedulerCallback handler;
    KThread* arg;
    u64 time;
} Event;
typedef struct {
    u64 now;
    Event event_queue;
} Scheduler;
struct E3DS {
    Scheduler sched;
    KThread caller;
    u32 words[4096];
};
#define CUR_THREAD (&s->caller)
#define IPC_CMD_OFF 0
#define PTR(x) ((void*) ((u8*) s->words + (x)))
#define DECL_PORT(name)                                                        \
    static void name(E3DS* s, IPCHeader cmd, u32 cmd_addr, u64* delay)
#define IPCHDR(n, t) (((n) << 6) | (t))
#define NS_TO_CYCLES(t) (t)
#define FIFO_foreach(it, q)                                                    \
    for (struct { Event* p; } it = {&(q)}; it.p; it.p = NULL)
static void remove_event(Scheduler* q, SchedulerCallback cb, KThread* t) {
    assert(q->event_queue.handler == cb && q->event_queue.arg == t);
    q->event_queue.handler = NULL;
}
static void thread_wakeup_timeout(E3DS* s, KThread* t) {
    t->awake = true;
}
static KEvent events[32];
static int handles;
#define HANDLE_GET_TYPED(h, type) ((h) && (h) < 32 ? &events[h] : NULL)
static KEvent* event_create(bool sticky) {
    return &events[++handles];
}
static u32 srvobj_make_handle(E3DS* s, u32* hdr) {
    return handles;
}
static void event_signal(E3DS* s, KEvent* event) {
    ++event->signals;
}
#define ka_free(p) abort()
#include "nwm.c"

static typeof(w) consoles[2];
static E3DS kernel[2];
static int side;
static u32* select_console(int which) {
    consoles[side] = w;
    side = which;
    w = consoles[side];
    wireless_tick(&kernel[side]);
    return kernel[side].words;
}
static u64 delay;
#define call(service, op)                                                      \
    do {                                                                       \
        delay = 0;                                                             \
        service(&kernel[side], (IPCHeader){op, 0}, 0, &delay);                 \
    } while (0)

int main(void) {
    unsetenv("RGDS_CTR_WIRELESS");
    call(nwm_uds, 0x1b);
    assert(w.fd == -1 && kernel[0].words[1] == 0xc9411002);
    wireless_close();
    int fd[2];
#ifdef __linux__
    fd[0] = open_peer(0x7f000001);
    fd[1] = open_peer(0x7f000002);
    assert(fd[0] >= 0 && fd[1] >= 0);
#else
    assert(socketpair(AF_UNIX, SOCK_DGRAM, 0, fd) == 0);
#endif
    for (int i = 0; i < 2; i++) {
        consoles[i].tried = true;
        consoles[i].fd = fd[i];
        consoles[i].me = (State){
            .session = i + 1, .magic = 123, .game = 0x30700, .status = IDLE};
        w = consoles[i];
        assert(new_identity());
        consoles[i] = w;
        kernel[i].words[64] = (0x2000 << 14) | 2;
        kernel[i].words[65] = 1024;
    }
    w = consoles[0];
    u32* c = select_console(0);
    call(dlp_srvr, 1);
    call(dlp_srvr, 5);
    c = select_console(1);
    call(dlp_fkcl, 1);
    call(dlp_fkcl, 5);
    c[1] = 1;
    call(dlp_fkcl, 9);
    assert(!c[1] && c[256] == 0x307);
    memcpy(c + 1, c + 258, 6);
    call(dlp_fkcl, 11);
    assert(!c[1]);
    c = select_console(0);
    assert(w.me.guest == JOINED);
    call(dlp_srvr, 7);
    select_console(1);
    assert(w.me.phase == WAIT_HOST);
    c = select_console(0);
    assert(w.me.phase == NEED_KEY);
    memcpy(c + 1, "123456789", 9);
    call(dlp_srvr, 8);
    c = select_console(1);
    assert(w.me.phase == DONE);
    call(dlp_fkcl, 15);
    assert(!memcmp(c + 2, "123456789", 9));
    call(dlp_fkcl, 2);
    c = select_console(0);
    call(dlp_srvr, 2);
    call(nwm_uds, 0x1b);
    memset(c + 256, 0, 264);
    c[2] = 264 << 14;
    c[3] = 1024;
    c[260] = htonl(0x30710);
    call(nwm_uds, 0x1d);
    assert(w.me.status == HOST);
    c = select_console(1);
    call(nwm_uds, 0x1b);
    c[1] = 4096;
    c[4] = ~0u;
    c[15] = 0x30710;
    c[16] = 0;
    c[19] = 4096 << 4;
    c[20] = 1024;
    call(nwm_uds, 15);
    assert(c[258] == 1);
    memcpy(c + 256, w.peer.net, 264);
    c[3] = 264 << 14;
    c[4] = 1024;
    call(nwm_uds, 0x1e);
    assert(w.me.status == JOINING && delay && c[1]);
    kernel[1].sched.event_queue =
        (Event){thread_wakeup_timeout, &kernel[1].caller, delay};
    select_console(0);
    assert(w.linked && w.me.net[28] == 2);
    c = select_console(1);
    assert(w.linked && kernel[1].caller.awake && !c[1]);
    c[1] = 4;
    c[3] = 0xf3;
    c[4] = 0xffff;
    call(nwm_uds, 18);
    u32 event = c[3];
    c = select_console(0);
    c[2] = 0xffff;
    c[3] = 0xf3;
    c[5] = 4;
    c[7] = 4 << 14;
    c[8] = 1024;
    c[256] = 0x12345678;
    call(nwm_uds, 23);
    c = select_console(1);
    assert(events[event].signals == 1);
    c[1] = 4;
    c[3] = 4;
    call(nwm_uds, 20);
    assert(c[2] == 4 && c[3] == 1 && c[256] == 0x12345678);
    // APT record sizes and nonce placement from the MK7 lobby.
    c = select_console(0);
    u8 plain[96], sealed[112];
    for (int i = 0; i < 96; i++) plain[i] = i;
    memcpy(c + 256, plain, sizeof plain);
    u32 wrap[] = {112, 96, 12, 10, 0x60a, 1024, 0x70c, 2048};
    memcpy(c + 1, wrap, sizeof wrap);
    wireless_apt(&kernel[0], c, true);
    assert(c[1] == 0);
    memcpy(sealed, c + 512, sizeof sealed);
    c = select_console(1);
    u32 unwrap[] = {96, 112, 12, 10, 0x70a, 1024, 0x60c, 2048};
    memcpy(c + 1, unwrap, sizeof unwrap);
    memcpy(c + 256, sealed, sizeof sealed);
    wireless_apt(&kernel[1], c, false);
    assert(c[1] == 0 && !memcmp(c + 512, plain, sizeof plain));
    memset(c + 512, 0x5a, sizeof plain);
    memcpy(c + 1, unwrap, sizeof unwrap);
    sealed[111] ^= 1;
    memcpy(c + 256, sealed, sizeof sealed);
    wireless_apt(&kernel[1], c, false);
    assert(c[1] != 0);
    for (int i = 0; i < 24; i++) assert(c[512 + i] == 0x5a5a5a5a);
    // A datagram on a different channel cannot wake or fill this binding.
    select_console(0);
    u32 other = 123;
    transmit(0xf4, &other, sizeof other);
    select_console(1);
    assert(!binding(4)->count && events[event].signals == 1);
    // One full queue drops extra datagrams without overwriting unread ones.
    select_console(0);
    for (u32 i = 1; i <= 18; i++) {
        transmit(0xf3, &i, sizeof i);
        select_console(1);
        select_console(0);
    }
    select_console(1);
    assert(binding(4)->count == 16);
    for (u32 i = 1; i <= 16; i++) {
        c[1] = 4;
        c[3] = 4;
        call(nwm_uds, 20);
        assert(c[2] == 4 && c[256] == i);
    }
    // A stale datagram and a different game must not change membership.
    Packet stale = {.state = w.peer};
    stale.state.status = IDLE;
    assert(send(fd[0], &stale, offsetof(Packet, data), 0) > 0);
    stale.state.game++;
    stale.state.sequence++;
    assert(send(fd[0], &stale, offsetof(Packet, data), 0) > 0);
    select_console(1);
    assert(w.linked);
    w.seen = now_ms() - 6000;
    wireless_tick(&kernel[1]);
    assert(!w.linked && w.me.status == IDLE);
    wireless_close();
    select_console(0);
    wireless_close();
    puts("Download Play, UDS discovery, join, packet delivery and timeout "
         "passed");
}
