// The bionic ABI differences the sample apps never touch, checked from bionic-built code. Built against the NDK's
// shared libc++, so it also loads two libraries that need each other's symbols.
#include <android/asset_manager_jni.h>
#include <android/log.h>
#include <jni.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <condition_variable>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

static int failures;
#define CHECK(what)                                                                                                    \
    do {                                                                                                               \
        bool ok = (what);                                                                                              \
        failures += !ok;                                                                                               \
        __android_log_print(ok ? ANDROID_LOG_INFO : ANDROID_LOG_ERROR, "probe", "%s %s", ok ? "ok  " : "FAIL", #what); \
    } while (0)

struct Shifted { // bionic aligns its locks to 4 bytes
    int before = 1;
    pthread_mutex_t mutex = PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP;
    pthread_cond_t ready = PTHREAD_COND_INITIALIZER;
    int after = 2;
};

struct Guarded { // a neighbour written over shows a lock larger than bionic's
    pthread_mutex_t mutex = PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP;
    long after_mutex = 0x1234;
    sem_t semaphore;
    long after_semaphore = 0x5678;
    pthread_attr_t attr;
    long after_attr = 0x9abc;
};

static thread_local int per_thread = 7;
static std::string built_before_main = "constructed";

static int thrown(int value) {
    try {
        if (value) {
            throw std::runtime_error("from bionic code");
        }
    } catch (const std::exception& e) {
        return !strcmp(e.what(), "from bionic code");
    }
    return 0;
}

extern "C" JNIEXPORT jint JNICALL Java_rgds_Probe_run(JNIEnv* env, jobject self, jobject assets) {
    CHECK(built_before_main == "constructed");
    CHECK(thrown(1));

    char text[64];
    snprintf(text, sizeof(text), "%d %.3f %s %lld", 5, 2.5, "x", 1LL << 40);
    CHECK(!strcmp(text, "5 2.500 x 1099511627776"));

    Guarded g;
    CHECK(!pthread_mutex_lock(&g.mutex) && !pthread_mutex_lock(&g.mutex));
    CHECK(!pthread_mutex_unlock(&g.mutex) && !pthread_mutex_unlock(&g.mutex) && !pthread_mutex_destroy(&g.mutex));
    CHECK(!sem_init(&g.semaphore, 0, 1) && !sem_wait(&g.semaphore) && sem_trywait(&g.semaphore));
    CHECK(!pthread_attr_init(&g.attr) && !pthread_attr_setstacksize(&g.attr, 2 << 20));
    CHECK(g.after_mutex == 0x1234 && g.after_semaphore == 0x5678 && g.after_attr == 0x9abc);

    alignas(8) Shifted shifted;
    CHECK((uintptr_t)&shifted.mutex % 8 == 4);
    CHECK(!pthread_mutex_lock(&shifted.mutex) && !pthread_mutex_lock(&shifted.mutex));
    CHECK(!pthread_mutex_unlock(&shifted.mutex) && !pthread_mutex_unlock(&shifted.mutex));
    CHECK(!pthread_cond_signal(&shifted.ready) && shifted.before == 1 && shifted.after == 2);

    std::mutex mutex;
    std::condition_variable ready;
    int total = 0, done = 0;
    std::vector<std::thread> threads;
    for (int i = 0; i < 4; i++) {
        threads.emplace_back([&] {
            per_thread++;
            for (int n = 0; n < 10000; n++) {
                std::lock_guard<std::mutex> lock(mutex);
                total++;
            }
            std::lock_guard<std::mutex> lock(mutex);
            done += per_thread == 8;
            ready.notify_one();
        });
    }
    {
        std::unique_lock<std::mutex> lock(mutex);
        ready.wait(lock, [&] { return done == 4; });
    }
    for (auto& t : threads) {
        t.join();
    }
    CHECK(total == 40000 && per_thread == 7);
    CHECK(sysconf(_SC_PAGESIZE) == getpagesize() && sysconf(_SC_NPROCESSORS_ONLN) > 0);

    AAsset* asset = AAssetManager_open(AAssetManager_fromJava(env, assets), "hello.txt", AASSET_MODE_BUFFER);
    CHECK(asset && AAsset_getLength(asset) == 5 && !memcmp(AAsset_getBuffer(asset), "hello", 5));
    CHECK(!AAssetManager_open(AAssetManager_fromJava(env, assets), "absent", AASSET_MODE_BUFFER));

    jstring made = env->NewStringUTF("jni");
    const char* chars = env->GetStringUTFChars(made, nullptr);
    CHECK(!strcmp(chars, "jni"));
    env->ReleaseStringUTFChars(made, chars);
    jmethodID method = env->GetMethodID(env->GetObjectClass(self), "vibrate", "(I)V");
    env->CallVoidMethod(self, method, 20);
    CHECK(!env->ExceptionCheck());
    return failures;
}
