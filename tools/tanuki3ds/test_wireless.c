// Minimal kernel fixture. Both consoles run the service from the ARM build.
#include <assert.h>
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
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

typedef struct {
    char name[32];
    int ping_ms;
    bool me, host, live;
} WirelessPlayer;

static int convert_utf16(char* out, size_t size, const u16* text, size_t length) {
    size_t n = 0;
    while (n < length && n < size && text[n]) {
        out[n] = (char)text[n], n++;
    }
    out[n] = 0;
    return n;
}

// The handheld's radio: wlan0 is 10.79.4.1 or .2. Between them is a local socket pair and not UDP, where a packet can
// arrive a moment after it left: here it is there at once, and time is ours.
static int wlan = 1, air[2] = {-1, -1};

static int fake_getifaddrs(struct ifaddrs** list) {
    static struct sockaddr_in addr;
    static struct ifaddrs one = {.ifa_name = "wlan0", .ifa_addr = (void*)&addr};
    addr = (struct sockaddr_in){.sin_family = AF_INET, .sin_addr.s_addr = htonl(0x0a4f0400 + wlan)};
    *list = &one;
    return 0;
}

static int end_of(const void* endpoint) {
    const struct sockaddr_in* a = endpoint;
    u32 addr = ntohl(a->sin_addr.s_addr);
    assert(addr >> 2 == 0x0a4f0400 >> 2 && ntohs(a->sin_port) == 7065);
    return (addr & 3) - 1;
}

static int fake_bind(int fd, const void* endpoint, socklen_t size) {
    int end = end_of(endpoint), room = 256 * 1024;
    if (air[0] < 0) {
        assert(!socketpair(AF_UNIX, SOCK_DGRAM, 0, air));
        for (int i = 0; i < 2; i++) {
            setsockopt(air[i], SOL_SOCKET, SO_SNDBUF, &room, sizeof room);
            setsockopt(air[i], SOL_SOCKET, SO_RCVBUF, &room, sizeof room);
        }
    }
    // what was sent before it was open is lost
    for (char c; recv(air[end], &c, 1, MSG_DONTWAIT) >= 0;) {}
    return dup2(air[end], fd) < 0 ? -1 : 0;
}

static int fake_connect(int fd, const void* endpoint, socklen_t size) {
    return end_of(endpoint) < 0 ? -1 : 0;
}

static u32 ms = 1000000;

static int fake_clock(clockid_t id, struct timespec* t) {
    *t = (struct timespec){ms / 1000, ms % 1000 * 1000000};
    return 0;
}

#define getifaddrs fake_getifaddrs
#define freeifaddrs(list) ((void)(list))
#define bind fake_bind
#define connect fake_connect
#define clock_gettime fake_clock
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

// Which ids open the radio, and which game each stands for
static void ids(void) {
    static const char* bad[] = {"",
                                "CTR0003070",
                                "CTR000307001",
                                "CTR00030700-",
                                "CTR00030700-041",
                                "CTR00030700-04100",
                                "CTR00030700 0410",
                                "CTR0003070G",
                                "CTR00030700-041G",
                                "NTR00030700",
                                "CTR0003 700",
                                "CTR000307ab",
                                "CTR0x030700"};
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; i++) {
        setenv("RGDS_CTR_WIRELESS", bad[i], 1);
        begin();
        assert(w.fd == -1 && wireless_session() == (i > 0) && !wireless_players(&(WirelessPlayer){}, 1));
        wireless_close();
    }
    u32 seen[3];
    static const char* good[] = {"CTR00030700", "CTR00030700-0410", "CTR00030700-0000"};
    for (int i = 0; i < 3; i++) {
        setenv("RGDS_CTR_WIRELESS", good[i], 1);
        begin();
        assert(w.fd >= 0 && w.me.game == 0x30700 && wireless_session());
        seen[i] = w.me.magic;
        wireless_close();
    }
    assert(seen[0] == 0x32475352 && seen[1] != seen[0] && seen[2] != seen[0] && seen[1] != seen[2]);
}

// Two consoles on a channel, as they are after a game's lobby
static void link_up(const char* first, const char* second) {
    static const char* ids[2];
    ids[0] = first, ids[1] = second;
    memset(consoles, 0, sizeof consoles);
    memset(kernel, 0, sizeof kernel);
    handles = 0;
    for (int i = 0; i < 2; i++) {
        setenv("RGDS_CTR_WIRELESS", ids[i], 1);
        w = (typeof(w)){.fd = -1};
        wlan = i + 1;
        begin();
        assert(w.fd >= 0);
        ms += 5; // sessions differ
        side = i;
        kernel[i].words[64] = 0x2000 << 14 | 2;
        kernel[i].words[65] = 1024;
        u32* c = kernel[i].words;
        u16 name[] = {i ? 'K' : 'A', i ? 'i' : 'd', i ? 'm' : 'a', 0};
        memcpy((u8*)(c + 2) + 8, name, sizeof name);
        c[2] = i + 1;
        call(nwm_uds, 0x1b);
        consoles[i] = w;
    }
    w = consoles[side = 0];
    u32* c = kernel[0].words;
    memset(c + 256, 0, 264);
    c[2] = 264 << 14;
    c[3] = 1024;
    c[260] = htonl(0x30710);
    call(nwm_uds, 0x1d);
    c = select_console(1);
    memcpy(c + 256, w.peer.net, 264);
    c[3] = 264 << 14;
    c[4] = 1024;
    call(nwm_uds, 0x1e);
    select_console(0);
    select_console(1);
    for (int i = 0; i < 2; i++) {
        c = select_console(i);
        c[1] = 9, c[3] = 7, c[4] = 0xffff;
        call(nwm_uds, 18);
    }
}

static void say(u32 value) {
    u32* c = kernel[side].words;
    c[2] = 0xffff, c[3] = 7, c[5] = 4, c[7] = 4 << 14, c[8] = 1024, c[256] = value;
    call(nwm_uds, 23);
}

static u32 hear(void) {
    u32* c = kernel[side].words;
    c[1] = 9, c[3] = 4;
    call(nwm_uds, 20);
    return c[2] == 4 ? c[256] : 0;
}

static void menu_and_goodbye(void) {
    WirelessPlayer p[3];
    link_up("CTR00030700-0410", "CTR00030700-0410");
    assert(w.linked && consoles[0].linked);
    // half a trip there, a wait that does not count, half a trip back
    select_console(0);
    transmit(0, NULL, 0);
    ms += 7;
    select_console(1);
    w.next = 0;
    ms += 50;
    wireless_tick(&kernel[1]);
    ms += 8;
    select_console(0);
    assert(wireless_players(p, 3) == 2 && wireless_players(p, 1) == 1);
    assert(p[0].me && p[0].host && p[0].live && !strcmp(p[0].name, "Ada") && !p[0].ping_ms);
    assert(!p[1].me && !p[1].host && p[1].live && !strcmp(p[1].name, "Kim") && p[1].ping_ms == 15);
    setenv("RGDS_PLAYER_NAME", "Bo", 1);
    assert(wireless_players(p, 3) == 2 && !strcmp(p[0].name, "Bo") && !strcmp(p[1].name, "Kim"));
    unsetenv("RGDS_PLAYER_NAME");
    // 30 s under the menu: this side only ticks, the other plays on, and both count the time together
    assert(!wireless_linked());
    for (int i = 0; i < 30000 / 16; i++) {
        ms += 16;
        select_console(1);
        assert(w.linked);
        say(i + 1);
        select_console(0);
        assert(w.linked);
    }
    assert(wireless_linked() == 30);
    assert(hear() == 1); // the oldest of a full queue
    say(77);
    select_console(1);
    assert(hear() == 77);
    // the goodbye ends it at once, and what is still on its way does not bring the friend back
    select_console(0);
    Packet late = {.state = w.me};
    late.state.sequence += 50;
    int from = dup(w.fd);
    select_console(1);
    u32 before = events[w.event].signals;
    typeof(w) here = w;
    w = consoles[0];
    wireless_close();
    consoles[0] = w;
    w = here;
    wireless_tick(&kernel[1]);
    assert(!w.linked && w.me.status == IDLE && !w.peer.session && events[w.event].signals > before);
    assert(wireless_players(p, 3) == 1);
    assert(send(from, &late, offsetof(Packet, data), 0) > 0);
    wireless_tick(&kernel[1]);
    assert(!w.peer.session);
    close(from);
    wireless_close();
    // without the ticks the other side gives up after 5 s
    link_up("CTR00030700", "CTR00030700");
    for (int i = 0; i < 5100 / 16; i++) {
        ms += 16;
        wireless_tick(&kernel[1]);
    }
    assert(!w.linked);
    ms += 60000; // alone is not together
    wireless_tick(&kernel[1]);
    assert(wireless_linked() == 5);
    wireless_close();
    w = consoles[0];
    wireless_close();
    // different versions are different games
    link_up("CTR00030700", "CTR00030700-0410");
    ms += 60000;
    wireless_tick(&kernel[1]);
    assert(!w.linked && !w.peer.session && !consoles[0].linked && !wireless_linked());
    wireless_close();
    w = consoles[0];
    wireless_close();
}

static void sixteen_binds(void) {
    link_up("CTR00030700", "CTR00030700");
    u32* c = kernel[1].words;
    for (u32 id = 100; id < 115; id++) {
        c[1] = id, c[3] = id, c[4] = 0xffff;
        call(nwm_uds, 18);
        assert(!c[1]);
    }
    c[1] = 115;
    call(nwm_uds, 18);
    assert(c[1]);
    select_console(0);
    transmit(114, "last", 4);
    select_console(1);
    assert(binding(114)->count == 1);
    wireless_close();
    w = consoles[0];
    wireless_close();
}

static void strangers(void) {
    link_up("CTR00030700", "CTR00030700");
    static u8 noise[2000];
    srand(1);
    static typeof(w) before;
    before = w;
    for (int i = 0; i < 20000; i++) {
        int n = rand() % 1600;
        for (int j = 0; j < n; j++) {
            noise[j] = rand();
        }
        // a third with the right first words, which are no secret, and a size that is not the packet's
        if (i % 3 == 0) {
            memcpy(noise, &consoles[0].me, 20);
            memset(noise + offsetof(Packet, size), 255, 2);
        }
        send(consoles[0].fd, noise, n, 0);
        wireless_tick(&kernel[1]);
        assert(!memcmp(&w, &before, sizeof w));
    }
    // well-formed packets with any contents may end the session, and nothing else
    Packet p;
    for (int i = 0; i < 20000; i++) {
        for (unsigned j = 0; j < sizeof p; j++) {
            ((u8*)&p)[j] = rand();
        }
        p.state.magic = w.me.magic;
        p.state.game = w.me.game;
        p.state.sequence = i;
        if (i % 4) {
            p.state.session = 5, p.state.target = w.me.session, p.state.status = rand() % 12;
        }
        if (i % 8 == 1) {
            memcpy(p.state.net, consoles[0].me.net, 63);
        }
        p.state.role = rand() % 4;
        p.state.phase = rand() % 11;
        p.size = rand() % (MAX_DATA + 40);
        p.channel = 7;
        size_t n = offsetof(Packet, data) + p.size;
        send(consoles[0].fd, &p, n < sizeof p ? n : sizeof p, 0);
        ms += rand() % 200;
        wireless_tick(&kernel[1]);
        static const u32 services[] = {11, 13, 14, 15, 17, 20, 26, 31, 34};
        u32* c = kernel[1].words;
        for (int j = 1; j < 24; j++) {
            c[j] = rand() % 3;
        }
        u32 op = services[rand() % 9];
        if (op == 15 || op == 34) {
            c[1] = 0x1000, c[op == 15 ? 19 : 17] = 0x1000 << 4, c[op == 15 ? 20 : 18] = 2048;
        }
        if (op == 20) {
            c[1] = 9, c[3] = 0x2000;
        }
        call(nwm_uds, op);
        w.me.role = i % 3;
        call(dlp_srvr, 12 + i % 2);
        call(dlp_fkcl, 7 + i % 3);
        call(dlp_fkcl, 12 + i % 3);
        wireless_players(&(WirelessPlayer){}, 1);
        w.gone = 0;
    }
    wireless_close();
    w = consoles[0];
    wireless_close();
}

int main(void) {
    ids();
    menu_and_goodbye();
    sixteen_binds();
    strangers();
    handles = 0;
    w = (typeof(w)){.fd = -1};
    memset(kernel, 0, sizeof kernel);
    memset(consoles, 0, sizeof consoles);
    memset(events, 0, sizeof events);
    side = 0;
    unsetenv("RGDS_CTR_WIRELESS");
    call(nwm_uds, 0x1b);
    assert(w.fd == -1 && kernel[0].words[1] == 0xc9411002);
    wireless_close();
    int fd[2];
    fd[0] = open_peer(0x0a4f0401);
    fd[1] = open_peer(0x0a4f0402);
    assert(fd[0] >= 0 && fd[1] >= 0);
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
    puts("ids, menu, goodbye, strangers, Download Play, UDS discovery, join, packet delivery and timeout passed");
}
