/*
 * lwIP, once per process, plus the two pieces the lwIP options point at
 * (the checksum and the TCP hook). The interface over the access point is in
 * wl_net_eth.c; the sockets are in wl_sock.c.
 *
 * Only lwIP headers here, no system socket headers: lwIP's sockets.h has its
 * own struct sockaddr.
 */
#include "wl_net.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>

#include "lwip/init.h"
#include "lwip/priv/tcp_priv.h"
#include "lwip/sys.h"
#include "lwip/tcp.h"
#include "lwip/tcpip.h"

#include "wl_log.h"

#define TAG "net"

/* lwIP's own checksum (inet_chksum.c, LWIP_CHKSUM_ALGORITHM in lwipopts.h).
 * The prototype is in wl_net.h: lwIP does not put it in a header. */

/* ---------------- lwIP, once ---------------- */

static pthread_once_t lwip_once = PTHREAD_ONCE_INIT;
static int lwip_state = -1;

static void tcpip_ready(void *arg)
{
    sys_sem_signal((sys_sem_t *)arg);
}

static void lwip_start(void)
{
    sys_sem_t ready;
    if (sys_sem_new(&ready, 0) != ERR_OK) {
        LOGE(TAG, "lwIP: no semaphore");
        return;
    }
    tcpip_init(tcpip_ready, &ready);
    sys_arch_sem_wait(&ready, 0);
    sys_sem_free(&ready);
    lwip_state = 0;
    LOGI(TAG, "lwIP %s started", LWIP_VERSION_STRING);
}

int wl_net_init(void)
{
    pthread_once(&lwip_once, lwip_start);
    return lwip_state;
}

/* ---------------- the TCP hook ---------------- */

void wl_net_ack_hook(struct tcp_pcb *pcb)
{
    /* Nothing to do. The CarPlay port held the ACK back until the end of one
     * USB transfer, so that a burst of frames went out with one ACK. Over the
     * access point the frames come one by one, and lwIP's own rule is the
     * right one. See wl_net.h. */
    (void)pcb;
}

/* ---------------- the checksum ---------------- */

unsigned short wl_lwip_chksum(const void *dataptr, int len)
{
    return lwip_standard_chksum(dataptr, len);
}
