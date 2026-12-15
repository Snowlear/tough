/*
 * Tough network, where the system gives no way to send (Linux, built with no C library and no shared ones):
 * none, so net_post is 0 and a game goes on without its sends.
 */
#include "tough.h"
#include "net.h"

int netio_open(void) { return 0; }
int netio_post(const char *url, const char *type, const void *body, int len) {
    (void)url; (void)type; (void)body; (void)len;
    return -1;
}
