/* zig cc tools/net_get_test.c -o build/net_get_test
   Test Android queue semantics without a network or a platform thread. */
#include <assert.h>
#include <setjmp.h>
#include <stdlib.h>
#include <string.h>
#define __ANDROID__ 1
#include "../engine/net.c"

static jmp_buf idle;
static i64 now;
static int posts, gets, length, code;
i64 plat_now_us(void) { return now; }
void *plat_alloc(usize n) { return malloc(n); }
void plat_free(void *p, usize n) { (void)n; free(p); }
void *mem_copy(void *d, const void *s, usize n) { return memcpy(d,s,n); }
usize str_len(const char *s) { return strlen(s); }
void plat_wake_all(volatile i32 *p) { (void)p; }
void plat_wait(volatile i32 *p, i32 v) { (void)p; (void)v; longjmp(idle,1); }
int plat_thread_start(void (*fn)(void *), void *arg, usize stack) {
    (void)fn; (void)arg; (void)stack; return 1;
}
int netio_open(void) { return 1; }
int netio_post(const char *url, const char *type, const void *body, int len) {
    (void)url; (void)type;
    assert(len==3 && !memcmp(body,"abc",3));
    posts++;
    return 204;
}
int netio_get(const char *url, u8 *reply, int *len, i64 deadline) {
    (void)url;
    assert(now < deadline);
    gets++;
    *len=length;
    memset(reply,'x',NET_GET_MAX);
    return code;
}
static void pump(void) { if(!setjmp(idle)) sender(NULL); }
int main(void) {
    char buf[129]={0};
    const char url[]="https://example.invalid/settings";
    int n=-1;
    assert(!net_get("http://example.invalid/") && !net_get("https://x\n"));
    int id=net_get(url), post=net_post(url,NULL,"abc",3);
    assert(id && post && !net_get_result(id,buf,128,&n) && !n);
    code=200; length=128; pump();
    assert(net_result(id)==-1 && net_get_result(post,buf,128,&n)==-1);
    assert(net_result(post)==204 && posts==1 && gets==1);
    assert(net_get_result(id,buf,128,&n)==200 && n==128 && buf[127]=='x' && !buf[128]);
    assert(net_get_result(id,buf,128,&n)==-1 && n==0);
    buf[0]='!';
    id=net_get(url); pump();
    assert(net_get_result(id,buf,127,&n)==-1 && !n && buf[0]=='!');
    length=129; id=net_get(url); pump();
    assert(net_get_result(id,buf,129,&n)==-1 && !n && buf[0]=='!');
    code=302; length=0; id=net_get(url); pump();
    assert(net_get_result(id,buf,128,&n)==302 && !n && buf[0]=='!');
    id=net_get(url); now+=GET_US+1;
    assert(net_get_result(id,buf,128,&n)==-1 && !n);
    pump(); assert(gets==4);
    return 0;
}
