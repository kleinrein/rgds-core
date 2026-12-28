// sound.c: see sound.h.
#define _GNU_SOURCE
#include "sound.h"

#include <alsa/asoundlib.h>
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

enum {
    RATE = 48000,
    PIECE = 480,       // 10 ms
    BUFFER_US = 32000, // three of the shared output's periods: what a busy moment may last
};

static int server = -1;

// The route file (headphones, Bluetooth) is read when an output opens, so a change means opening again.
static int64_t route(void) {
    struct stat s;
    return stat("/run/rgds/audio-out.conf", &s) ? 0 : (int64_t)s.st_mtim.tv_sec * 1000000000 + s.st_mtim.tv_nsec;
}

static snd_pcm_t* output(void) {
    snd_config_update_free_global();
    snd_pcm_t* pcm = NULL;
    int error = snd_pcm_open(&pcm, "default", SND_PCM_STREAM_PLAYBACK, 0);
    if (error >= 0) {
        error = snd_pcm_set_params(pcm, SND_PCM_FORMAT_S16_LE, SND_PCM_ACCESS_RW_INTERLEAVED, 2, RATE, 1, BUFFER_US);
    }
    if (error < 0) {
        fprintf(stderr, "sound: %s\n", snd_strerror(error));
        if (pcm) {
            snd_pcm_close(pcm);
        }
        return NULL;
    }
    snd_pcm_uframes_t buffer = 0, period = 0;
    snd_pcm_get_params(pcm, &buffer, &period);
    fprintf(stderr, "sound: on, %lu frames in pieces of %lu\n", buffer, period);
    return pcm;
}

static void play(int client) {
    int16_t piece[PIECE * 2];
    snd_pcm_t* pcm = output();
    int64_t from = route();
    unsigned pieces = 0, gaps = 0;
    int loudest = 0;
    size_t held = 0;
    for (ssize_t n; (n = recv(client, (char*)piece + held, sizeof(piece) - held, 0)) > 0;) {
        held += n;
        if (held < sizeof(piece)) {
            continue;
        }
        held = 0;
        if (++pieces % 50 == 0 && route() != from) {
            from = route();
            if (pcm) {
                snd_pcm_close(pcm);
            }
            pcm = output();
        }
        for (int i = 0; i < PIECE * 2; ++i) {
            const int level = piece[i] < 0 ? -piece[i] : piece[i];
            loudest = level > loudest ? level : loudest;
        }
        if (pieces % 1000 == 0) {
            fprintf(stderr, "sound: %u s, %u gaps, loudest %d\n", pieces / 100, gaps, loudest);
        }
        snd_pcm_sframes_t delay = 0;
        for (int done = 0, tries = 0; pcm && done < PIECE;) {
            const snd_pcm_sframes_t w = snd_pcm_writei(pcm, piece + done * 2, PIECE - done);
            if (w >= 0) {
                done += w;
                continue;
            }
            gaps += w == -EPIPE;
            if (++tries > 3 || snd_pcm_recover(pcm, w, 1) < 0) {
                fprintf(stderr, "sound: %s\n", snd_strerror(w));
                snd_pcm_close(pcm);
                pcm = NULL, from = 0; // tried again within half a second
            }
        }
        if (!pcm || snd_pcm_delay(pcm, &delay) < 0 || delay < 0) {
            delay = 0;
        }
        if (!pcm) {
            nanosleep(&(struct timespec){0, 10000000}, NULL);
        }
        const int32_t answer[2] = {PIECE, delay};
        if (send(client, answer, sizeof(answer), MSG_NOSIGNAL) != sizeof(answer)) {
            break;
        }
    }
    if (pcm) {
        snd_pcm_drain(pcm);
        snd_pcm_close(pcm);
    }
    fprintf(stderr, "sound: off after %.1f s, %u gaps, loudest %d\n", pieces / 100., gaps, loudest);
}

static void* serve(void* nothing) {
    (void)nothing;
    const struct sched_param urgent = {.sched_priority = 5};
    pthread_setschedparam(pthread_self(), SCHED_RR, &urgent);
    for (;;) {
        const int client = accept4(server, NULL, NULL, SOCK_CLOEXEC);
        if (client < 0) {
            if (errno == EINTR || errno == ECONNABORTED) {
                continue;
            }
            return NULL;
        }
        play(client);
        close(client);
    }
}

int sound_open(const char* path) {
    struct sockaddr_un address = {.sun_family = AF_UNIX};
    snprintf(address.sun_path, sizeof(address.sun_path), "%s", path);
    unlink(path); // the last game's
    server = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    pthread_t thread;
    if (server < 0 || bind(server, (struct sockaddr*)&address, sizeof(address)) || chmod(path, 0666) ||
        listen(server, 1) || pthread_create(&thread, NULL, serve, NULL)) {
        perror("sound");
        return -1;
    }
    pthread_detach(thread);
    return 0;
}
