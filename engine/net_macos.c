/*
 * Tough network, macOS: NSURLSession, the system's own HTTP (its TLS, its certificates, the machine's proxy),
 * called through the Objective-C runtime as the rest of the platform is (macos.h). One ephemeral session for
 * every send: no cookies, no cache. Its answer comes to a block - made here by hand, laid out as the compiler
 * lays out one (the blocks ABI), since the engine is built without blocks - on a thread of the session's own;
 * net.c's sender thread waits for it. A redirect is answered with "not followed" by the session's delegate, a
 * class made at run time, so the game sees the 3xx itself, as on the other systems.
 */
#include "macos.h"
#include "net.h"

typedef struct { usize reserved, size; const char *signature; } BlockInfo;
typedef struct {
    void *isa;
    i32 flags, reserved;
    void *invoke;                                    /* invoke(the block, its arguments...) */
    const BlockInfo *info;
    volatile i32 *done;                              /* what it holds (copied with it to the heap) */
    i32 *status;
} Block;
enum { BLOCK_HAS_SIGNATURE = 1 << 30 };

static id session;
static void *stack_block;                            /* _NSConcreteStackBlock: what a block made on the stack is */
static void *(*pool_push)(void);
static void (*pool_pop)(void *);

/* ^(NSData *data, NSURLResponse *response, NSError *error): the session's thread */
static void answered(Block *b, id data, id response, id error) {
    (void)data;
    *b->status = !error && response ? (i32)O(i64)(response, S("statusCode")) : -1;
    __atomic_store_n(b->done, 1, __ATOMIC_RELEASE);
    plat_wake_all(b->done);
}

/* -URLSession:task:willPerformHTTPRedirection:newRequest:completionHandler: - handler(nil): not followed */
static void no_redirect(id self, void *cmd, id s, id task, id response, id request, Block *handler) {
    (void)self; (void)cmd; (void)s; (void)task; (void)response; (void)request;
    ((void (*)(Block *, id))handler->invoke)(handler, 0);
}

int netio_open(void) {
    if (!mac_runtime()) return 0;
    void *objc = mac_lib("/usr/lib/libobjc.A.dylib");
    id (*class_new)(id, const char *, usize) = dlsym(objc, "objc_allocateClassPair");
    void (*class_register)(id) = dlsym(objc, "objc_registerClassPair");
    i8 (*class_method)(id, void *, void *, const char *) = dlsym(objc, "class_addMethod");
    *(void **)&pool_push = dlsym(objc, "objc_autoreleasePoolPush");
    *(void **)&pool_pop = dlsym(objc, "objc_autoreleasePoolPop");
    stack_block = dlsym(MAC_RTLD_DEFAULT, "_NSConcreteStackBlock");
    if (!class_new || !class_register || !class_method || !pool_push || !pool_pop || !stack_block ||
        !mac_class("NSURLSession")) return 0;
    id cls = mac_class("ToughNetDelegate");
    if (!cls) {
        cls = class_new(mac_class("NSObject"), "ToughNetDelegate", 0);
        if (!cls) return 0;
        class_method(cls, S("URLSession:task:willPerformHTTPRedirection:newRequest:completionHandler:"),
                     (void *)no_redirect, "v@:@@@@@?");
        class_register(cls);
    }
    void *pool = pool_push();
    id config = O(id)(mac_class("NSURLSessionConfiguration"), S("ephemeralSessionConfiguration"));
    O(void, f64)(config, S("setTimeoutIntervalForRequest:"), 15.0);    /* silence before it gives up */
    O(void, f64)(config, S("setTimeoutIntervalForResource:"), 30.0);   /* the whole send */
    O(void, i8)(config, S("setHTTPShouldSetCookies:"), 0);
    O(void, u64)(config, S("setHTTPCookieAcceptPolicy:"), 1);          /* NSHTTPCookieAcceptPolicyNever */
    O(void, id)(config, S("setURLCache:"), 0);
    id delegate = O(id)(O(id)(cls, S("alloc")), S("init"));
    session = mac_retain(O(id, id, id, id)(mac_class("NSURLSession"), S("sessionWithConfiguration:delegate:delegateQueue:"),
                                           config, delegate, 0));
    mac_release(delegate);                           /* the session holds it */
    pool_pop(pool);
    return session != 0;
}

int netio_post(const char *url, const char *type, const void *body, int len) {
    static const BlockInfo info = {0, sizeof(Block), "v32@?0@8@16@24"};
    volatile i32 done = 0;
    i32 status = -1;
    void *pool = pool_push();
    id address = mac_str(url), kind = mac_str(type);  /* nil if not UTF-8: NSURL would throw on it */
    id u = address && kind ? O(id, id)(mac_class("NSURL"), S("URLWithString:"), address) : 0;
    id request = u ? O(id, id)(mac_class("NSMutableURLRequest"), S("requestWithURL:"), u) : 0;
    if (request) {
        O(void, id)(request, S("setHTTPMethod:"), mac_str("POST"));
        O(void, id, id)(request, S("setValue:forHTTPHeaderField:"), kind, mac_str("Content-Type"));
        O(void, id)(request, S("setHTTPBody:"), O(id, const void *, u64)(mac_class("NSData"), S("dataWithBytes:length:"), body, (u64)len));
        O(void, i8)(request, S("setHTTPShouldHandleCookies:"), 0);
        Block b = {stack_block, BLOCK_HAS_SIGNATURE, 0, (void *)answered, &info, &done, &status};   /* the session copies it */
        id task = O(id, id, void *)(session, S("dataTaskWithRequest:completionHandler:"), request, &b);
        if (task) {
            O(void)(task, S("resume"));
            while (!__atomic_load_n(&done, __ATOMIC_ACQUIRE)) plat_wait(&done, 0);
        }
    }
    pool_pop(pool);
    return status;
}
