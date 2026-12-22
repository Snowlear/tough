/*
 * The network's two halves (inside the engine; a game uses net_* from tough.h). net.c keeps what the game asks
 * for: the sends, their ids, how each ended, and the one thread that sends them in turn. The system does the
 * sending itself: net_android.c with Android's own HTTPS (java.net), net_win32.c with WinHTTP, net_macos.c with
 * NSURLSession, net_none.c nothing (Linux). Both are built into an archive, so a game that never calls net_*
 * links neither.
 */
#ifndef TOUGH_NET_H
#define TOUGH_NET_H

/* net.c asks the system */
int netio_open(void);                               /* the game's thread, at the first send: 1 the system can send, 0 not here */
/* the sender's thread (always the same one): one POST, waited for. type is never 0. The HTTP status, or -1 when
 * no answer came (no network, the name not found, TLS, the time up) */
int netio_post(const char *url, const char *type, const void *body, int len);
#define NET_GET_MAX 128
#ifdef __ANDROID__
int netio_get(const char *url, u8 *reply, int *len, i64 deadline);
#endif

#endif
