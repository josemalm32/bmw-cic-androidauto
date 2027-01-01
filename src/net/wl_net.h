/*
 * lwIP for the CIC: the network stack of the access point (src/net/wl_net_eth.c)
 * and the socket facade the protocols use (src/net/wl_sock.c).
 *
 * The CarPlay port also had a second interface here: the phone's CDC NCM
 * function, with NTB16 framing over the USB bulk pipes, for a wired CarPlay
 * session. That path is not used by Android Auto and is not carried over. What
 * stays is the part both need: lwIP itself, started once per process, and the
 * checksum and the TCP hook that the lwIP options point at.
 */
#ifndef WL_NET_H
#define WL_NET_H

#include <stddef.h>

/* Starts lwIP and its tcpip thread, once per process; later calls return at
 * once. wl_sock.c calls it before its first socket, and wl_net_eth.c calls it
 * before it starts the access point interface.
 * Returns 0, or -1 (logged). */
int wl_net_init(void);

/* How TCP data is acknowledged. lwipopts.h's LWIP_HOOK_TCP_INPACKET_PCB calls
 * this for a segment with data on an ESTABLISHED pcb, before lwIP handles it.
 * The CarPlay port used it to hold the ACK back until the end of one USB
 * transfer, so that a burst of frames went out with one ACK. The access point
 * has no such burst: the frames come one by one over the air, and lwIP's own
 * rule is the right one. The hook is therefore empty. It stays because
 * lwipopts.h names it. */
struct tcp_pcb;
void wl_net_ack_hook(struct tcp_pcb *pcb);

/* The checksum lwIP uses (LWIP_CHKSUM in lwipopts.h). lwIP's own, called
 * through this name so that the port can be timed later without touching
 * lwIP. */
unsigned short wl_lwip_chksum(const void *dataptr, int len);

/* lwIP's own checksum, the one wl_lwip_chksum calls. Declared here because
 * lwipopts.h names it and lwIP does not put it in a header. */
unsigned short lwip_standard_chksum(const void *dataptr, int len);

#endif
