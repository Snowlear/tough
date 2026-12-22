/*
 * Tough network, Android: the system's own HTTPS, the one every app's java.net.HttpURLConnection is (its TLS, its
 * certificates, the phone's proxy). It is Java, called from C: net.c's sender thread joins Java's machine once and
 * stays, and each send is URL.openConnection, the body written, the status read. The classes are the system's,
 * so FindClass on that thread finds them; nothing of ours is added to the package but the INTERNET permission,
 * which build_android.sh asks for in a game that calls net_post.
 * The sender is a thread of the process, not of the activity: a send goes on while the game is put aside.
 */
#include "tough.h"
#include "net.h"

typedef union { u8 z; i32 i; i64 j; void *l; } JValue;
#define JNI(env, n, type) ((type)(*(void ***)(env))[n])
typedef struct { void *callbacks, *vm, *env, *object; } Activity;           /* the start of ANativeActivity */
extern Activity *tough_android_activity;                                     /* platform_android.c */

#define WAIT_MS 15000                                /* to connect, and again for the answer */

static void *env;                                    /* the sender thread's JNI table */
static void *url_class, *url_new, *url_open;
static void *c_connect_time, *c_read_time, *c_redirects, *c_caches, *c_output, *c_method, *c_header, *c_length,
            *c_stream, *c_status, *c_disconnect, *s_write, *s_close;

static int failed(void) {
    if (!JNI(env, 228, u8 (*)(void *))(env)) return 0;                                       /* ExceptionCheck */
    JNI(env, 17, void (*)(void *))(env);                                                     /* ExceptionClear */
    return 1;
}
static void *find(const char *name) {
    void *c = JNI(env, 6, void *(*)(void *, const char *))(env, name);                      /* FindClass */
    return failed() ? 0 : c;
}
static void *method(void *cls, const char *name, const char *sig) {
    void *m = cls ? JNI(env, 33, void *(*)(void *, void *, const char *, const char *))(env, cls, name, sig) : 0;   /* GetMethodID */
    return failed() ? 0 : m;
}
static void *string(const char *s) {
    void *r = JNI(env, 167, void *(*)(void *, const char *))(env, s);                       /* NewStringUTF */
    return failed() ? 0 : r;
}
static void *call_object(void *obj, void *m, const JValue *args) {
    void *r = JNI(env, 36, void *(*)(void *, void *, void *, const JValue *))(env, obj, m, args);   /* CallObjectMethodA */
    return failed() ? 0 : r;
}
static int call_int(void *obj, void *m, i32 *out) {
    *out = JNI(env, 51, i32 (*)(void *, void *, void *, const JValue *))(env, obj, m, 0);   /* CallIntMethodA */
    return !failed();
}
static int call(void *obj, void *m, const JValue *args) {
    JNI(env, 63, void (*)(void *, void *, void *, const JValue *))(env, obj, m, args);      /* CallVoidMethodA */
    return !failed();
}
static int call_i(void *obj, void *m, i32 i) { JValue v; v.j = 0; v.i = i; return call(obj, m, &v); }
static int call_z(void *obj, void *m, int z) { JValue v; v.j = 0; v.z = (u8)(z != 0); return call(obj, m, &v); }

/* the classes and methods, once, on the sender's thread: 0 if anything is missing */
static int prepare(void) {
    static int state;                                 /* 0 not tried, 1 ready, -1 missing */
    if (state) return state > 0;
    state = -1;
    void *vm = tough_android_activity ? tough_android_activity->vm : 0;
    if (!vm || JNI(vm, 4, i32 (*)(void *, void **, void *))(vm, &env, 0) != 0 || !env) return 0;   /* AttachCurrentThread */
    if (JNI(env, 19, i32 (*)(void *, i32))(env, 8) != 0) { failed(); return 0; }              /* PushLocalFrame */
    void *url = find("java/net/URL"), *conn = find("java/net/HttpURLConnection"), *out = find("java/io/OutputStream");
    url_new = method(url, "<init>", "(Ljava/lang/String;)V");
    url_open = method(url, "openConnection", "()Ljava/net/URLConnection;");
    c_connect_time = method(conn, "setConnectTimeout", "(I)V");
    c_read_time = method(conn, "setReadTimeout", "(I)V");
    c_redirects = method(conn, "setInstanceFollowRedirects", "(Z)V");
    c_caches = method(conn, "setUseCaches", "(Z)V");
    c_output = method(conn, "setDoOutput", "(Z)V");
    c_method = method(conn, "setRequestMethod", "(Ljava/lang/String;)V");
    c_header = method(conn, "setRequestProperty", "(Ljava/lang/String;Ljava/lang/String;)V");
    c_length = method(conn, "setFixedLengthStreamingMode", "(I)V");
    c_stream = method(conn, "getOutputStream", "()Ljava/io/OutputStream;");
    c_status = method(conn, "getResponseCode", "()I");
    c_disconnect = method(conn, "disconnect", "()V");
    s_write = method(out, "write", "([B)V");
    s_close = method(out, "close", "()V");
    int ok = url_new && url_open && c_connect_time && c_read_time && c_redirects && c_caches && c_output && c_method &&
             c_header && c_length && c_stream && c_status && c_disconnect && s_write && s_close;
    if (ok) url_class = JNI(env, 21, void *(*)(void *, void *))(env, url);                 /* NewGlobalRef */
    JNI(env, 20, void *(*)(void *, void *))(env, 0);                                         /* PopLocalFrame */
    if (!url_class) return 0;
    state = 1;
    return 1;
}

int netio_open(void) { return tough_android_activity && tough_android_activity->vm; }

/* Keep GET-only method resolution separate from POST. Read one byte past
   the cap to distinguish a full response from a truncated larger one. */
int netio_get(const char *url, u8 *reply, int *len, i64 deadline) {
    *len = 0;
    if (!prepare()) return -1;
    if (JNI(env, 19, i32 (*)(void *, i32))(env, 16) != 0) { failed(); return -1; }
    i32 status = -1;
    void *conn = find("java/net/HttpURLConnection"), *input = find("java/io/InputStream");
    void *stream = method(conn, "getInputStream", "()Ljava/io/InputStream;");
    void *read = method(input, "read", "()I"), *close = method(input, "close", "()V");
    JValue v = {0};
    v.l = string(url);
    void *u = v.l ? JNI(env, 30, void *(*)(void *, void *, void *, const JValue *))(env, url_class, url_new, &v) : 0;
    if (failed()) u = 0;
    void *c = u ? call_object(u, url_open, 0) : 0;
    if (c && stream && read && close && call_i(c, c_connect_time, 3000) && call_i(c, c_read_time, 3000) &&
        call_z(c, c_redirects, 0) && call_z(c, c_caches, 0) && plat_now_us() < deadline) {
        if (!call_int(c, c_status, &status)) status = -1;
        if (status == 200) {
            status = -1;
            void *in = call_object(c, stream, 0);
            if (in) {
                int n = 0;
                i32 b;
                while (plat_now_us() < deadline && call_int(in, read, &b)) {
                    if (b == -1) { *len = n; status = 200; break; }
                    if (b < 0 || b > 255 || n == NET_GET_MAX) break;
                    reply[n++] = (u8)b;
                }
                if (!call(in, close, 0)) status = -1;
            }
        }
    }
    if (c) call(c, c_disconnect, 0);
    JNI(env, 20, void *(*)(void *, void *))(env, 0);
    return status;
}

int netio_post(const char *url, const char *type, const void *body, int len) {
    if (!prepare() || JNI(env, 19, i32 (*)(void *, i32))(env, 16) != 0) return -1;          /* PushLocalFrame */
    i32 status = -1;
    JValue v[2];
    mem_set(v, 0, sizeof v);
    v[0].l = string(url);
    void *u = v[0].l ? JNI(env, 30, void *(*)(void *, void *, void *, const JValue *))(env, url_class, url_new, v) : 0;   /* NewObjectA */
    if (failed()) u = 0;
    void *c = u ? call_object(u, url_open, 0) : 0;
    void *bytes = c ? JNI(env, 176, void *(*)(void *, i32))(env, len) : 0;                  /* NewByteArray */
    if (failed()) bytes = 0;
    if (bytes && len)
        JNI(env, 208, void (*)(void *, void *, i32, i32, const void *))(env, bytes, 0, len, body);   /* SetByteArrayRegion */
    int ok = bytes && !failed() && call_i(c, c_connect_time, WAIT_MS) && call_i(c, c_read_time, WAIT_MS) &&
             call_z(c, c_redirects, 0) && call_z(c, c_caches, 0) && call_z(c, c_output, 1);
    if (ok) {
        v[0].l = string("POST");
        ok = v[0].l && call(c, c_method, v);
    }
    if (ok) {
        v[0].l = string("Content-Type");
        v[1].l = string(type);
        ok = v[0].l && v[1].l && call(c, c_header, v) && call_i(c, c_length, len);
    }
    void *out = ok ? call_object(c, c_stream, 0) : 0;   /* connects: the TLS handshake is here */
    if (out) {
        v[0].l = bytes;
        ok = call(out, s_write, v);
        ok = call(out, s_close, 0) && ok;
        if (ok && !call_int(c, c_status, &status)) status = -1;
    }
    if (c) call(c, c_disconnect, 0);
    JNI(env, 20, void *(*)(void *, void *))(env, 0);                                         /* PopLocalFrame */
    return status;
}
