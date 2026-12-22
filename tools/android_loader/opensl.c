// The slice of OpenSL ES games use: PCM buffer-queue players mixed into one SDL device.
#include "loader.h"
#include <SDL.h>
#include <SLES/OpenSLES.h>
#include <SLES/OpenSLES_Android.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct Player Player;

// An interface pointer points at its vtable pointer; `self` follows it
typedef struct {
    const void* table;
    void* self;
} Interface;

struct Player {
    Interface object, play, queue, volume, sends;
    SDL_AudioStream* stream;
    const void* buffers[64];
    SLuint32 sizes[64], head, count, limit, played;
    int state;
    float gain;
    slAndroidSimpleBufferQueueCallback callback;
    void* context;
    Player* next;
};

static SDL_AudioDeviceID device;
static Player* players;
static Interface engine_object, engine, mix;
static uint64_t mixed, loud;

static struct SLInterfaceID_ id_store[7];

enum {
    ID_ENGINE,
    ID_PLAY,
    ID_QUEUE,
    ID_ANDROID_QUEUE,
    ID_VOLUME,
    ID_SEND,
    ID_REVERB
};

static const SLInterfaceID ids[7] = {&id_store[0], &id_store[1], &id_store[2], &id_store[3],
                                     &id_store[4], &id_store[5], &id_store[6]};
#define SELF(interface) ((Player*)((const Interface*)(interface))->self)
#define UNSUPPORTED SL_RESULT_FEATURE_UNSUPPORTED

static SLresult fine(void) {
    return SL_RESULT_SUCCESS;
}

static SLresult unsupported(void) {
    return UNSUPPORTED;
}

static void SDLCALL mix_audio(void* user, Uint8* out, int size) {
    (void)user;
    float *into = (float*)out, piece[2048];
    size_t want = (size_t)size / sizeof(float);
    memset(out, 0, (size_t)size);
    for (Player* p = players; p; p = p->next) {
        size_t at = 0;
        while (p->state == SL_PLAYSTATE_PLAYING && at < want) {
            size_t part = want - at < COUNT(piece) ? want - at : COUNT(piece);
            int got = SDL_AudioStreamGet(p->stream, piece, (int)(part * sizeof(float)));
            if (got > 0) {
                for (size_t i = 0; i < (size_t)got / sizeof(float); i++) {
                    into[at++] += piece[i] * p->gain;
                }
            } else if (p->count) {
                SDL_AudioStreamPut(p->stream, p->buffers[p->head], (int)p->sizes[p->head]);
                p->head = (p->head + 1) % COUNT(p->buffers);
                p->count--;
                p->played++;
                if (p->callback) { // refills the queue; SDL's device lock is recursive
                    p->callback((SLAndroidSimpleBufferQueueItf)&p->queue, p->context);
                }
            } else {
                break;
            }
        }
    }
    for (size_t i = 0; i < want; i++) {
        into[i] = into[i] > 1 ? 1 : into[i] < -1 ? -1 : into[i];
        loud += fabsf(into[i]) > 0.001f;
    }
    mixed += want;
}

void sound_report(void) {
    SDL_LockAudioDevice(device);
    int count = 0;
    SLuint32 played = 0;
    for (Player* p = players; p; p = p->next) {
        count++;
        played += p->played;
    }
    SAY("sound: %d players, %u buffers, %.2f s mixed, %.2f s of it not silent", count, played, (double)mixed / 96000,
        (double)loud / 96000);
    SDL_UnlockAudioDevice(device);
}

static SLresult set_state(SLPlayItf self, SLuint32 state) {
    SDL_LockAudioDevice(device);
    SELF(self)->state = (int)state;
    SDL_UnlockAudioDevice(device);
    return SL_RESULT_SUCCESS;
}

static SLresult get_state(SLPlayItf self, SLuint32* state) {
    *state = (SLuint32)SELF(self)->state;
    return SL_RESULT_SUCCESS;
}

static SLresult enqueue(SLAndroidSimpleBufferQueueItf self, const void* data, SLuint32 size) {
    Player* p = SELF(self);
    SLresult result = SL_RESULT_BUFFER_INSUFFICIENT;
    SDL_LockAudioDevice(device);
    if (p->count < p->limit) {
        SLuint32 at = (p->head + p->count++) % COUNT(p->buffers);
        p->buffers[at] = data;
        p->sizes[at] = size;
        result = SL_RESULT_SUCCESS;
    }
    SDL_UnlockAudioDevice(device);
    return result;
}

static SLresult clear(SLAndroidSimpleBufferQueueItf self) {
    Player* p = SELF(self);
    SDL_LockAudioDevice(device);
    p->count = 0;
    SDL_AudioStreamClear(p->stream);
    SDL_UnlockAudioDevice(device);
    return SL_RESULT_SUCCESS;
}

static SLresult queue_state(SLAndroidSimpleBufferQueueItf self, SLAndroidSimpleBufferQueueState* state) {
    SDL_LockAudioDevice(device);
    state->count = SELF(self)->count;
    state->index = SELF(self)->played;
    SDL_UnlockAudioDevice(device);
    return SL_RESULT_SUCCESS;
}

static SLresult set_callback(SLAndroidSimpleBufferQueueItf self, slAndroidSimpleBufferQueueCallback callback,
                             void* context) {
    SDL_LockAudioDevice(device);
    SELF(self)->callback = callback;
    SELF(self)->context = context;
    SDL_UnlockAudioDevice(device);
    return SL_RESULT_SUCCESS;
}

static SLresult set_volume(SLVolumeItf self, SLmillibel level) {
    SELF(self)->gain = level <= SL_MILLIBEL_MIN ? 0 : powf(10, (float)level / 2000);
    return SL_RESULT_SUCCESS;
}

static SLresult max_volume(SLVolumeItf self, SLmillibel* level) {
    (void)self;
    *level = 0;
    return SL_RESULT_SUCCESS;
}

static SLresult player_interface(SLObjectItf self, const SLInterfaceID id, void* out) {
    Player* p = SELF(self);
    Interface* found = id == ids[ID_PLAY]                                   ? &p->play
                       : id == ids[ID_QUEUE] || id == ids[ID_ANDROID_QUEUE] ? &p->queue
                       : id == ids[ID_VOLUME]                               ? &p->volume
                       : id == ids[ID_SEND]                                 ? &p->sends
                                                                            : NULL;
    *(Interface**)out = found;
    return found ? SL_RESULT_SUCCESS : UNSUPPORTED;
}

static void player_destroy(SLObjectItf self) {
    Player* p = SELF(self);
    SDL_LockAudioDevice(device);
    for (Player** at = &players; *at; at = &(*at)->next) {
        if (*at == p) {
            *at = p->next;
            break;
        }
    }
    SDL_UnlockAudioDevice(device);
    SDL_FreeAudioStream(p->stream);
    free(p);
}

static void keep(SLObjectItf self) {
    (void)self; // the engine and its output live as long as the program
}

// Slots left out would be NULL calls, so every table starts from `unsupported`
#define TABLE(type, name, ...)                                                                                         \
    static const void* name(void) {                                                                                    \
        static union {                                                                                                 \
            struct type##_ table;                                                                                      \
            void* slots[sizeof(struct type##_) / sizeof(void*)];                                                       \
        } made;                                                                                                        \
        if (!made.slots[0]) {                                                                                          \
            for (size_t i = 0; i < COUNT(made.slots); i++) {                                                           \
                made.slots[i] = (void*)unsupported;                                                                    \
            }                                                                                                          \
            struct type##_* t = &made.table;                                                                           \
            __VA_ARGS__                                                                                                \
        }                                                                                                              \
        return &made;                                                                                                  \
    }

TABLE(SLPlayItf, play_table, t->SetPlayState = set_state; t->GetPlayState = get_state;)
TABLE(SLAndroidSimpleBufferQueueItf, queue_table, t->Enqueue = enqueue; t->Clear = clear; t->GetState = queue_state;
      t->RegisterCallback = set_callback;)
TABLE(SLVolumeItf, volume_table, t->SetVolumeLevel = set_volume; t->GetMaxVolumeLevel = max_volume;)
TABLE(SLEffectSendItf, sends_table, t->EnableEffectSend = (void*)fine;)
TABLE(SLObjectItf, player_table, t->Realize = (void*)fine; t->GetInterface = player_interface;
      t->Destroy = player_destroy;)

static SLresult create_player(SLEngineItf self, SLObjectItf* out, SLDataSource* source, SLDataSink* sink,
                              SLuint32 count, const SLInterfaceID* wanted, const SLboolean* required) {
    (void)self, (void)sink, (void)count, (void)wanted, (void)required;
    const SLDataLocator_AndroidSimpleBufferQueue* from = source->pLocator;
    const SLDataFormat_PCM* pcm = source->pFormat;
    if ((from->locatorType != SL_DATALOCATOR_BUFFERQUEUE &&
         from->locatorType != SL_DATALOCATOR_ANDROIDSIMPLEBUFFERQUEUE) ||
        pcm->formatType != SL_DATAFORMAT_PCM || (pcm->bitsPerSample != 8 && pcm->bitsPerSample != 16)) {
        SAY("sound source not supported");
        return SL_RESULT_CONTENT_UNSUPPORTED;
    }
    Player* p = calloc(1, sizeof(*p));
    p->stream = SDL_NewAudioStream(pcm->bitsPerSample == 8 ? AUDIO_U8 : AUDIO_S16LSB, (Uint8)pcm->numChannels,
                                   (int)(pcm->samplesPerSec / 1000), AUDIO_F32SYS, 2, 48000); // given in mHz
    if (!p->stream) {
        free(p);
        return SL_RESULT_CONTENT_UNSUPPORTED;
    }
    p->object = (Interface){player_table(), p};
    p->play = (Interface){play_table(), p};
    p->queue = (Interface){queue_table(), p};
    p->volume = (Interface){volume_table(), p};
    p->sends = (Interface){sends_table(), p};
    p->state = SL_PLAYSTATE_STOPPED;
    p->limit = from->numBuffers < COUNT(p->buffers) ? from->numBuffers : COUNT(p->buffers);
    p->gain = 1;
    SDL_LockAudioDevice(device);
    p->next = players;
    players = p;
    SDL_UnlockAudioDevice(device);
    *out = (SLObjectItf)&p->object;
    return SL_RESULT_SUCCESS;
}

static SLresult mix_interface(SLObjectItf self, const SLInterfaceID id, void* out) {
    (void)self, (void)id;
    *(void**)out = NULL; // no reverb
    return UNSUPPORTED;
}

TABLE(SLObjectItf, mix_table, t->Realize = (void*)fine; t->GetInterface = mix_interface; t->Destroy = keep;)

static SLresult create_mix(SLEngineItf self, SLObjectItf* out, SLuint32 count, const SLInterfaceID* wanted,
                           const SLboolean* required) {
    (void)self, (void)count, (void)wanted, (void)required;
    mix.table = mix_table();
    *out = (SLObjectItf)&mix;
    return SL_RESULT_SUCCESS;
}

TABLE(SLEngineItf, engine_table, t->CreateAudioPlayer = create_player; t->CreateOutputMix = create_mix;)

static SLresult engine_interface(SLObjectItf self, const SLInterfaceID id, void* out) {
    (void)self;
    engine.table = engine_table();
    *(Interface**)out = id == ids[ID_ENGINE] ? &engine : NULL;
    return id == ids[ID_ENGINE] ? SL_RESULT_SUCCESS : UNSUPPORTED;
}

TABLE(SLObjectItf, object_table, t->Realize = (void*)fine; t->GetInterface = engine_interface; t->Destroy = keep;)

static SLresult create_engine(SLObjectItf* out) {
    if (!device) {
        SDL_AudioSpec want = {
            .freq = 48000, .format = AUDIO_F32SYS, .channels = 2, .samples = 512, .callback = mix_audio};
        device = SDL_OpenAudioDevice(NULL, 0, &want, NULL, 0);
        if (!device) {
            SAY("no sound: %s", SDL_GetError());
            return SL_RESULT_RESOURCE_ERROR;
        }
        SDL_PauseAudioDevice(device, 0);
    }
    engine_object.table = object_table();
    *out = (SLObjectItf)&engine_object;
    return SL_RESULT_SUCCESS;
}

#define S(name, address) {name, (void*)(address)}
const Shim opensl_shims[] = {
    S("slCreateEngine", create_engine),
    S("SL_IID_ENGINE", &ids[ID_ENGINE]),
    S("SL_IID_PLAY", &ids[ID_PLAY]),
    S("SL_IID_BUFFERQUEUE", &ids[ID_QUEUE]),
    S("SL_IID_ANDROIDSIMPLEBUFFERQUEUE", &ids[ID_ANDROID_QUEUE]),
    S("SL_IID_VOLUME", &ids[ID_VOLUME]),
    S("SL_IID_EFFECTSEND", &ids[ID_SEND]),
    S("SL_IID_ENVIRONMENTALREVERB", &ids[ID_REVERB]),
    {0},
};
