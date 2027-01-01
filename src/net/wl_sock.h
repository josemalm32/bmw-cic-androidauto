/*
 * The socket facade over lwIP (wl_sock.c). Every blocking call takes a
 * timeout so that threads can notice a shutdown without relying on close()
 * waking them.
 */
#ifndef WL_SOCK_H
#define WL_SOCK_H

#include <stddef.h>
#include <stdint.h>

/* An opaque peer address (IPv4 or IPv6 with port). */
struct wl_addr {
    uint8_t storage[128];
    uint32_t len;
};

/* Result codes shared by the calls below. */
#define WL_SOCK_TIMEOUT 0
#define WL_SOCK_CLOSED (-1)

/* Binds and listens. address NULL means the dual-stack wildcard ("::", falling
 * back to 0.0.0.0), which is what DiPlay binds; port 0 picks a free port.
 * Returns the socket or -1, and the bound port through bound_port. */
int wl_sock_tcp_listen(const char *address, int port, int *bound_port);
int wl_sock_udp_open(const char *address, int *bound_port);
/* Opens a connection to addr (16 bytes, or 4 for IPv4; network order). Returns the socket, or -1 also when it is
 * not open after timeout_ms. */
int wl_sock_tcp_connect(const uint8_t *addr, int is_v6, int port, int timeout_ms);
#define WL_SOCK_ACCEPT_TIMEOUT (-2)
/* Returns the connection, -1 on error, or WL_SOCK_ACCEPT_TIMEOUT. */
int wl_sock_accept(int fd, int timeout_ms, struct wl_addr *peer);

/* Receives up to len bytes: > 0 bytes read, WL_SOCK_TIMEOUT, or WL_SOCK_CLOSED on
 * EOF or error. */
int wl_sock_recv(int fd, void *buf, size_t len, int timeout_ms);
int wl_sock_recvfrom(int fd, void *buf, size_t len, int timeout_ms, struct wl_addr *from);
/* Sends everything. Returns 0 or -1. */
int wl_sock_send_all(int fd, const void *buf, size_t len);
int wl_sock_sendto(int fd, const void *buf, size_t len, const struct wl_addr *to);

/* Unblocks a peer and any reader; the descriptor stays valid until closed. */
void wl_sock_shutdown(int fd);
void wl_sock_close(int fd);

/* TCP_NODELAY plus the keep-alive probing (idle 60 s, interval 10 s, three
 * probes: about ninety seconds of silence before the connection is given up,
 * which leaves the AA layer its sixty seconds to end the session itself). */
void wl_sock_tcp_tune(int fd);
/* Receive buffer for bursty UDP audio. */
void wl_sock_set_rcvbuf(int fd, int bytes);

void wl_addr_set_port(struct wl_addr *addr, int port);

#endif
