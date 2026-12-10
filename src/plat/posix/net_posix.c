#if defined(__linux__)
#  define _GNU_SOURCE        /* accept4 */
#else
#  define _POSIX_C_SOURCE 200809L
#  define _DARWIN_C_SOURCE   /* INADDR_LOOPBACK, SO_NOSIGPIPE */
#endif

#include "plat/net.h"

#include "core/alloc.h"
#include "plat/posix/posix_error.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

struct PlatSocket {
    int fd;
};

/* Sockets are closed on exec (a program started does not keep them) and never raise SIGPIPE:
 * Linux says so when it opens and sends, macOS with fcntl and SO_NOSIGPIPE. */
#if defined(__linux__)
#  define SEND_FLAGS MSG_NOSIGNAL

static int open_socket(void) { return socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0); }
static int accept_socket(int listener) { return accept4(listener, NULL, NULL, SOCK_CLOEXEC); }
#else
#  define SEND_FLAGS 0

static int prepared(int fd)
{
    int on = 1;
    if (fd >= 0) {
        fcntl(fd, F_SETFD, FD_CLOEXEC);
        setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on));
    }
    return fd;
}

static int open_socket(void) { return prepared(socket(AF_INET, SOCK_STREAM, 0)); }
static int accept_socket(int listener) { return prepared(accept(listener, NULL, NULL)); }
#endif

static PlatSocket *wrap(int fd)
{
    PlatSocket *s = CORE_NEW(PlatSocket);
    s->fd = fd;
    return s;
}

static struct sockaddr_in loopback(uint16_t port)
{
    struct sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    return a;
}

/* Small messages go out at once (no Nagle delay): debugging is
 * request and answer. */
static void no_delay(int fd)
{
    int on = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
}

CoreStatus plat_socket_listen(uint16_t port, PlatSocket **out, uint16_t *bound, CoreError *err)
{
    struct sockaddr_in a = loopback(port);
    socklen_t len = sizeof(a);
    int fd = open_socket();
    int on = 1;
    *out = NULL;
    if (fd < 0) {
        return posix_error(err, errno, "cannot open a socket", "127.0.0.1");
    }
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    if (bind(fd, (struct sockaddr *)&a, sizeof(a)) != 0 || listen(fd, 4) != 0 ||
        getsockname(fd, (struct sockaddr *)&a, &len) != 0) {
        CoreStatus status = posix_error(err, errno, "cannot listen on", "127.0.0.1");
        close(fd);
        return status;
    }
    *bound = ntohs(a.sin_port);
    *out = wrap(fd);
    return CORE_STATUS_OK;
}

static CoreStatus wait_readable(int fd, int timeout_ms, CoreError *err)
{
    struct pollfd p;
    int n;
    p.fd = fd;
    p.events = POLLIN;
    p.revents = 0;
    do {
        n = poll(&p, 1, timeout_ms);
    } while (n < 0 && errno == EINTR);
    if (n < 0) {
        return posix_error(err, errno, "cannot wait on", "socket");
    }
    return n == 0 ? CORE_STATUS_TIMEOUT : CORE_STATUS_OK;
}

CoreStatus plat_socket_accept(PlatSocket *listener, int timeout_ms, PlatSocket **out,
                              CoreError *err)
{
    CoreStatus status = wait_readable(listener->fd, timeout_ms, err);
    int fd;
    *out = NULL;
    if (status != CORE_STATUS_OK) {
        return status;
    }
    fd = accept_socket(listener->fd);
    if (fd < 0) {
        return posix_error(err, errno, "cannot accept on", "socket");
    }
    no_delay(fd);
    *out = wrap(fd);
    return CORE_STATUS_OK;
}

CoreStatus plat_socket_wait(PlatSocket *s, int timeout_ms, CoreError *err)
{
    return wait_readable(s->fd, timeout_ms, err);
}

CoreStatus plat_socket_connect(uint16_t port, PlatSocket **out, CoreError *err)
{
    struct sockaddr_in a = loopback(port);
    int fd = open_socket();
    *out = NULL;
    if (fd < 0) {
        return posix_error(err, errno, "cannot open a socket", "127.0.0.1");
    }
    if (connect(fd, (struct sockaddr *)&a, sizeof(a)) != 0) {
        CoreStatus status = posix_error(err, errno, "cannot connect to", "127.0.0.1");
        close(fd);
        return status;
    }
    no_delay(fd);
    *out = wrap(fd);
    return CORE_STATUS_OK;
}

CoreStatus plat_socket_send(PlatSocket *s, const void *data, size_t size, CoreError *err)
{
    const char *p = (const char *)data;
    while (size > 0) {
        ssize_t n = send(s->fd, p, size, SEND_FLAGS);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return posix_error(err, errno, "cannot send on", "socket");
        }
        p += n;
        size -= (size_t)n;
    }
    return CORE_STATUS_OK;
}

CoreStatus plat_socket_receive(PlatSocket *s, void *data, size_t size, size_t *got,
                               int timeout_ms, CoreError *err)
{
    CoreStatus status = wait_readable(s->fd, timeout_ms, err);
    ssize_t n;
    *got = 0;
    if (status != CORE_STATUS_OK) {
        return status;
    }
    do {
        n = recv(s->fd, data, size, 0);
    } while (n < 0 && errno == EINTR);
    if (n < 0) {
        if (errno == ECONNRESET) {
            return CORE_STATUS_OK;   /* the other side went: as closed */
        }
        return posix_error(err, errno, "cannot receive on", "socket");
    }
    *got = (size_t)n;
    return CORE_STATUS_OK;
}

void plat_socket_close(PlatSocket *s)
{
    if (s != NULL) {
        close(s->fd);
        core_free(s);
    }
}
