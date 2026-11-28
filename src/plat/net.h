/*
 * plat/net.h - Local sockets: connections between programs on this
 * computer (the IDE and its emulators, D-050).
 *
 * TCP on the loopback address (127.0.0.1) only, so nothing is reachable
 * from other computers and nothing is written to disk. Any program of the
 * same computer could connect: protocols on top check a token.
 *
 * Thread-safety: a socket is used by one thread at a time.
 */
#ifndef PLAT_NET_H
#define PLAT_NET_H

#include "core/status.h"

CORE_EXTERN_C_BEGIN

typedef struct PlatSocket PlatSocket;

/* Listens on 127.0.0.1:`port` (0: one the system chooses); *bound gets
 * the port. */
CoreStatus plat_socket_listen(uint16_t port, PlatSocket **out, uint16_t *bound, CoreError *err);

/* Waits up to `timeout_ms` (-1: forever) for a connection;
 * CORE_STATUS_TIMEOUT when none came. */
CoreStatus plat_socket_accept(PlatSocket *listener, int timeout_ms, PlatSocket **out,
                              CoreError *err);

/* Connects to 127.0.0.1:`port`. */
CoreStatus plat_socket_connect(uint16_t port, PlatSocket **out, CoreError *err);

/* Sends all `size` bytes. */
CoreStatus plat_socket_send(PlatSocket *socket, const void *data, size_t size, CoreError *err);

/* Receives what has arrived, up to `size` bytes, waiting up to
 * `timeout_ms` (-1: forever) for something: CORE_STATUS_TIMEOUT when
 * nothing came; OK with *got = 0 when the other side closed. */
CoreStatus plat_socket_receive(PlatSocket *socket, void *data, size_t size, size_t *got,
                               int timeout_ms, CoreError *err);

/* Waits up to `timeout_ms` (-1: forever) until something can be received (or the other
 * side closed), without receiving it: CORE_STATUS_TIMEOUT when nothing came. Another thread
 * may wait on a socket that one thread receives from (it wakes that one). */
CoreStatus plat_socket_wait(PlatSocket *socket, int timeout_ms, CoreError *err);

void plat_socket_close(PlatSocket *socket);

CORE_EXTERN_C_END

#endif /* PLAT_NET_H */
