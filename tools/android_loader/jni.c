// A JNI environment with no Java behind it: enough to answer the app's native code. Every slot not written here logs
// its name once and returns 0, which is how a new game shows what it needs.
#include "loader.h"
#include <jni.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char* type; // class name, or the text of a string
    bool text;
} Object;

typedef struct {
    const char *name, *signature;
} Method;

static struct JNINativeInterface table;
static struct JNIInvokeInterface vm_table;
static JNIEnv env = &table;
static JavaVM vm = &vm_table;

static void* object(const char* type, bool text) {
    Object* made = malloc(sizeof(*made));
    *made = (Object){strdup(type), text};
    return made;
}

void* jni_object(const char* class_name) {
    return object(class_name, false);
}

static jint get_version(JNIEnv* e) {
    (void)e;
    return JNI_VERSION_1_6;
}

static jclass find_class(JNIEnv* e, const char* name) {
    (void)e;
    return object(name, false);
}

static jclass object_class(JNIEnv* e, jobject o) {
    (void)e;
    return o;
}

static jobject new_ref(JNIEnv* e, jobject o) {
    (void)e;
    return o;
}

static void drop_ref(JNIEnv* e, jobject o) {
    (void)e, (void)o;
}

static jmethodID method_id(JNIEnv* e, jclass c, const char* name, const char* signature) {
    (void)e, (void)c;
    Method* made = malloc(sizeof(*made));
    *made = (Method){strdup(name), strdup(signature)};
    return (jmethodID)made;
}

// Every Call…Method form lands here. No game method is known yet: strings answer "", the rest 0.
static jobject call(JNIEnv* e, jobject o, jmethodID id, ...) {
    (void)e;
    const Method* m = (const Method*)id;
    SAY("Java call %s.%s%s", o ? ((Object*)o)->type : "?", m ? m->name : "?", m ? m->signature : "");
    return m && strstr(m->signature, ")Ljava/lang/String;") ? object("", true) : NULL;
}

static jfloat call_float(JNIEnv* e, jobject o, jmethodID id, ...) {
    call(e, o, id);
    return 0;
}

static jstring new_string(JNIEnv* e, const char* text) {
    (void)e;
    return object(text, true);
}

static const char* string_chars(JNIEnv* e, jstring s, jboolean* copied) {
    (void)e;
    if (copied) {
        *copied = JNI_FALSE;
    }
    return ((Object*)s)->type;
}

static void release_chars(JNIEnv* e, jstring s, const char* text) {
    (void)e, (void)s, (void)text;
}

static jsize string_length(JNIEnv* e, jstring s) {
    (void)e;
    return (jsize)strlen(((Object*)s)->type);
}

static jint register_natives(JNIEnv* e, jclass c, const JNINativeMethod* methods, jint count) {
    (void)e;
    for (jint i = 0; i < count; i++) {
        SAY("native %s.%s%s", ((Object*)c)->type, methods[i].name, methods[i].signature);
    }
    return 0;
}

static jint get_vm(JNIEnv* e, JavaVM** out) {
    (void)e;
    *out = &vm;
    return 0;
}

static jboolean no_exception(JNIEnv* e) {
    (void)e;
    return JNI_FALSE;
}

static jint vm_env(JavaVM* v, void** out, jint version) {
    (void)v, (void)version;
    *out = &env;
    return 0;
}

static jint vm_attach(JavaVM* v, JNIEnv** out, void* args) {
    (void)v, (void)args;
    *out = &env;
    return 0;
}

static jint vm_detach(JavaVM* v) {
    (void)v;
    return 0;
}

void* jni_vm(void) {
    return &vm;
}

void* jni_env(void) {
    if (table.GetVersion) {
        return &env;
    }
    void** slots = (void**)&table;
    for (size_t i = 0; i < sizeof(table) / sizeof(void*); i++) {
        char name[32];
        snprintf(name, sizeof(name), "JNI slot %zu", i);
        slots[i] = make_stub(name, false);
    }
    table.GetVersion = get_version;
    table.FindClass = find_class;
    table.GetObjectClass = object_class;
    table.NewGlobalRef = table.NewLocalRef = new_ref;
    table.DeleteGlobalRef = table.DeleteLocalRef = drop_ref;
    table.GetMethodID = table.GetStaticMethodID = method_id;
#define FORMS(kind, function)                                                                                          \
    table.Call##kind##Method = (void*)function;                                                                        \
    table.Call##kind##MethodV = (void*)function;                                                                       \
    table.Call##kind##MethodA = (void*)function;                                                                       \
    table.CallStatic##kind##Method = (void*)function;                                                                  \
    table.CallStatic##kind##MethodV = (void*)function;                                                                 \
    table.CallStatic##kind##MethodA = (void*)function;
    FORMS(Void, call)
    FORMS(Object, call)
    FORMS(Boolean, call)
    FORMS(Int, call)
    FORMS(Long, call)
    FORMS(Float, call_float)
    FORMS(Double, call_float)
    table.NewStringUTF = new_string;
    table.GetStringUTFChars = string_chars;
    table.ReleaseStringUTFChars = release_chars;
    table.GetStringUTFLength = string_length;
    table.RegisterNatives = register_natives;
    table.GetJavaVM = get_vm;
    table.ExceptionCheck = no_exception;
    vm_table.GetEnv = vm_env;
    vm_table.AttachCurrentThread = vm_attach;
    vm_table.AttachCurrentThreadAsDaemon = vm_attach;
    vm_table.DetachCurrentThread = vm_detach;
    return &env;
}
