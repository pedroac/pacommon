#include "loop.h"
#include "tunables.h"
#include <errno.h>
#include <sys/epoll.h>
#include <unistd.h>

#ifdef LOOP_TRACE  /* development aid: log which fd woke the daemon (make CFLAGS="-O2 -DLOOP_TRACE") */
#include <stdio.h>
#endif

/* One handler for each fd, in a table indexed by the fd: nothing to allocate or leak, and a removed fd has fn NULL, so an event of it that is
 * already waiting in the same loop_wait is dropped, not delivered to a context the caller may have freed. */
typedef struct { LoopFn fn; void *ctx; } Handler;

static Handler handlers[LOOP_FDS_MAX];
static int epfd = -1;

int loop_init(void) {
    epfd = epoll_create1(EPOLL_CLOEXEC);
    return epfd < 0 ? -1 : 0;
}

int loop_add(int fd, uint32_t events, LoopFn fn, void *ctx) {
    if (fd < 0 || fd >= LOOP_FDS_MAX || !fn) return -1;
#ifdef LOOP_TRACE
    fprintf(stderr, "registered fd=%d\n", fd);
#endif
    struct epoll_event ev = { .events = events, .data.fd = fd };
    if (epoll_ctl(epfd, EPOLL_CTL_ADD, fd, &ev) < 0) return -1;
    handlers[fd] = (Handler){ fn, ctx };
    return 0;
}

int loop_remove(int fd) {
    if (fd < 0 || fd >= LOOP_FDS_MAX) return -1;
    handlers[fd] = (Handler){ NULL, NULL };
    return epoll_ctl(epfd, EPOLL_CTL_DEL, fd, NULL);
}

int loop_wait(int timeout_ms) {
    struct epoll_event evs[8];
    int n = epoll_wait(epfd, evs, 8, timeout_ms);
    if (n < 0) return errno == EINTR ? 0 : -1;
    for (int i = 0; i < n; i++) {
        int fd = evs[i].data.fd;
        if (fd < 0 || fd >= LOOP_FDS_MAX || !handlers[fd].fn) continue;
#ifdef LOOP_TRACE
        fprintf(stderr, "wake fd=%d events=0x%x\n", fd, evs[i].events);
#endif
        handlers[fd].fn(handlers[fd].ctx, evs[i].events);
    }
    return 0;
}
