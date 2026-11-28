/*
 * Windows sockets (Winsock 2): TCP on 127.0.0.1, as plat/posix/net_posix.c.
 * Winsock starts once, the first time a socket is opened, and stays for the
 * life of the process. Sockets are not inherited by the programs this one
 * starts.
 */
#include "plat/net.h"

#include "core/alloc.h"
#include "plat/win/win_internal.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <string.h>

struct PlatSocket {
    SOCKET s;
};

static INIT_ONCE g_started = INIT_ONCE_STATIC_INIT;
static int       g_start_error;

static BOOL CALLBACK start_winsock(PINIT_ONCE once, PVOID parameter, PVOID *context)
{
    WSADATA data;
    CORE_UNUSED(once);
    CORE_UNUSED(parameter);
    CORE_UNUSED(context);
    g_start_error = WSAStartup(MAKEWORD(2, 2), &data);
    return TRUE;
}

static CoreStatus net_error(CoreError *err, const char *what, const char *subject)
{
    return win_error(err, (DWORD)WSAGetLastError(), what, subject);
}

static CoreStatus started(CoreError *err)
{
    InitOnceExecuteOnce(&g_started, start_winsock, NULL, NULL);
    return g_start_error == 0 ? CORE_STATUS_OK
                              : win_error(err, (DWORD)g_start_error, "cannot start", "Winsock");
}

static PlatSocket *wrap(SOCKET s)
{
    PlatSocket *p = CORE_NEW(PlatSocket);
    p->s = s;
    return p;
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

static SOCKET open_socket(void)
{
    return WSASocketW(AF_INET, SOCK_STREAM, IPPROTO_TCP, NULL, 0, WSA_FLAG_NO_HANDLE_INHERIT);
}

/* Small messages go out at once (no Nagle delay): debugging is request
 * and answer. */
static void no_delay(SOCKET s)
{
    BOOL on = TRUE;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char *)&on, sizeof(on));
}

CoreStatus plat_socket_listen(uint16_t port, PlatSocket **out, uint16_t *bound, CoreError *err)
{
    struct sockaddr_in a = loopback(port);
    int len = (int)sizeof(a);
    BOOL on = TRUE;
    SOCKET s;
    *out = NULL;
    if (started(err) != CORE_STATUS_OK) {
        return err ? err->code : CORE_STATUS_PLATFORM_ERROR;
    }
    s = open_socket();
    if (s == INVALID_SOCKET) {
        return net_error(err, "cannot open a socket", "127.0.0.1");
    }
    /* Windows' SO_REUSEADDR lets others take the port: exclusive instead. */
    setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char *)&on, sizeof(on));
    if (bind(s, (struct sockaddr *)&a, sizeof(a)) != 0 || listen(s, 4) != 0 ||
        getsockname(s, (struct sockaddr *)&a, &len) != 0) {
        CoreStatus status = net_error(err, "cannot listen on", "127.0.0.1");
        closesocket(s);
        return status;
    }
    *bound = ntohs(a.sin_port);
    *out = wrap(s);
    return CORE_STATUS_OK;
}

static CoreStatus wait_readable(SOCKET s, int timeout_ms, CoreError *err)
{
    WSAPOLLFD p;
    int n;
    p.fd = s;
    p.events = POLLRDNORM;
    p.revents = 0;
    n = WSAPoll(&p, 1, timeout_ms < 0 ? -1 : timeout_ms);
    if (n < 0) {
        return net_error(err, "cannot wait on", "socket");
    }
    return n == 0 ? CORE_STATUS_TIMEOUT : CORE_STATUS_OK;
}

CoreStatus plat_socket_accept(PlatSocket *listener, int timeout_ms, PlatSocket **out,
                              CoreError *err)
{
    CoreStatus status = wait_readable(listener->s, timeout_ms, err);
    SOCKET s;
    *out = NULL;
    if (status != CORE_STATUS_OK) {
        return status;
    }
    s = accept(listener->s, NULL, NULL);
    if (s == INVALID_SOCKET) {
        return net_error(err, "cannot accept on", "socket");
    }
    SetHandleInformation((HANDLE)s, HANDLE_FLAG_INHERIT, 0);
    no_delay(s);
    *out = wrap(s);
    return CORE_STATUS_OK;
}

CoreStatus plat_socket_wait(PlatSocket *s, int timeout_ms, CoreError *err)
{
    return wait_readable(s->s, timeout_ms, err);
}

CoreStatus plat_socket_connect(uint16_t port, PlatSocket **out, CoreError *err)
{
    struct sockaddr_in a = loopback(port);
    SOCKET s;
    *out = NULL;
    if (started(err) != CORE_STATUS_OK) {
        return err ? err->code : CORE_STATUS_PLATFORM_ERROR;
    }
    s = open_socket();
    if (s == INVALID_SOCKET) {
        return net_error(err, "cannot open a socket", "127.0.0.1");
    }
    if (connect(s, (struct sockaddr *)&a, sizeof(a)) != 0) {
        CoreStatus status = net_error(err, "cannot connect to", "127.0.0.1");
        closesocket(s);
        return status;
    }
    no_delay(s);
    *out = wrap(s);
    return CORE_STATUS_OK;
}

CoreStatus plat_socket_send(PlatSocket *s, const void *data, size_t size, CoreError *err)
{
    const char *p = (const char *)data;
    while (size > 0) {
        int n = send(s->s, p, (int)CORE_MIN(size, (size_t)0x40000000u), 0);
        if (n == SOCKET_ERROR) {
            return net_error(err, "cannot send on", "socket");
        }
        p += n;
        size -= (size_t)n;
    }
    return CORE_STATUS_OK;
}

CoreStatus plat_socket_receive(PlatSocket *s, void *data, size_t size, size_t *got,
                               int timeout_ms, CoreError *err)
{
    CoreStatus status = wait_readable(s->s, timeout_ms, err);
    int n;
    *got = 0;
    if (status != CORE_STATUS_OK) {
        return status;
    }
    n = recv(s->s, (char *)data, (int)CORE_MIN(size, (size_t)0x40000000u), 0);
    if (n == SOCKET_ERROR) {
        int code = WSAGetLastError();
        if (code == WSAECONNRESET || code == WSAECONNABORTED) {
            return CORE_STATUS_OK;   /* the other side went: as closed */
        }
        return net_error(err, "cannot receive on", "socket");
    }
    *got = (size_t)n;
    return CORE_STATUS_OK;
}

void plat_socket_close(PlatSocket *s)
{
    if (s != NULL) {
        closesocket(s->s);
        core_free(s);
    }
}
