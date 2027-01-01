/*
 * The wireless projection protocol (WPP): what the phone and the head unit
 * say to each other over Bluetooth RFCOMM before the phone joins the access
 * point and opens the TCP connection.
 *
 * The phone finds the head unit over Bluetooth SDP, connects to the RFCOMM
 * channel of the Android Auto service and waits for the head unit to send
 * the Wi-Fi credentials and the address of the projection endpoint.
 *
 * The wire format of WPP is not the AA format:
 *
 *   frame = payload length u16 BE | message type u16 BE | protobuf payload
 *
 * After the TCP connection is up, the AA format takes over and the rest of
 * the session is the same as over USB.
 */
#ifndef AA_WPP_H
#define AA_WPP_H

#include <stddef.h>
#include <stdint.h>

/* The message types.
 *
 * The numbers are the ones the phone uses on the air, from the two analyses of
 * the protocol that agree on them (the reference document of the projection
 * protocol and the notes of the head unit that talks to a phone of the same
 * generation).  A wrong number makes the phone ignore every message and hang
 * up on the channel, which is what a phone that pairs and drops does.
 *
 * The field numbers inside the messages are the other half of it: the analyses
 * disagree there, one set for the phones of the 16.x generation and one for
 * the newer ones.  The numbers below are the ones the schema of the phone
 * itself and the head units that work in the field agree on; the older set
 * shifts every field by one and is a #define away. */
enum {
    WPP_WIFI_START_REQUEST = 1,
    WPP_WIFI_INFO_REQUEST = 2,        /* deprecated */
    WPP_WIFI_INFO_RESPONSE = 3,       /* deprecated */
    WPP_WIFI_VERSION_REQUEST = 4,
    WPP_WIFI_VERSION_RESPONSE = 5,
    WPP_WIFI_CONNECT_STATUS = 6,      /* deprecated */
    WPP_WIFI_START_RESPONSE = 7,
    WPP_WIFI_PING_REQUEST = 8,
    WPP_WIFI_PING_RESPONSE = 9,
    WPP_WIFI_CONNECTION_REJECTION = 10,
    WPP_WIFI_SETUP_INFO = 11,
};

/* The protocol version the head unit announces. The head unit that works in the
 * field announces 6.0, and the phone takes anything from 4 up. */
#define WPP_VERSION_MAJOR 6
#define WPP_VERSION_MINOR 0

/* The state of the projection: the phone understands 0 (success) and the
 * negative numbers for the failures. */
#define WPP_STATUS_SUCCESS 0

/* The security mode of the access point. WPA2 personal is 8. */
#define WPP_SECURITY_WPA2_PERSONAL 8

/* The TCP port the phone connects to for the projection. */
#define WPP_PROJECTION_PORT 5277

/* How long the head unit waits for the first word of the phone before it says
 * where its server is anyway. The phone answers the version request at once;
 * the wait is for the phone that does not. */
#ifndef WPP_VERSION_TIMEOUT_MS
#define WPP_VERSION_TIMEOUT_MS 10000
#endif

struct aa_wpp;

/* Sends bytes to the phone. Returns the number of bytes taken, or < 0. */
typedef int (*aa_wpp_send_fn)(void *user, const uint8_t *b, size_t n);

struct aa_wpp_cfg {
    /* The access point the phone is to join. */
    const char *ssid;
    const char *bssid;        /* "aa:bb:cc:dd:ee:ff" */
    const char *passphrase;   /* the WPA2 pre-shared key */
    uint8_t channel;          /* the channel of the access point */
    /* The endpoint the phone is to connect to after it joined the network. */
    const char *ip_address;   /* "192.168.50.1" */
    uint16_t port;            /* WPP_PROJECTION_PORT */
    aa_wpp_send_fn send;
    void *user;
    /* Called when the phone answered the version request and the setup
     * information went out. The caller may now wait for the TCP connection. */
    void (*on_ready)(void *user);
    /* Called when the phone refused. */
    void (*on_rejected)(void *user, int reason);
};

/* Creates the protocol state. Does not send anything yet. */
struct aa_wpp *aa_wpp_create(const struct aa_wpp_cfg *cfg);
void aa_wpp_destroy(struct aa_wpp *w);

/* Starts the handshake: the version request goes out. Call it when the
 * RFCOMM connection with the phone is up. */
int aa_wpp_start(struct aa_wpp *w);

/* Feeds bytes received from the phone. Returns the number of bytes taken, or
 * < 0 on a protocol error. A frame may be split over several calls. */
int aa_wpp_feed(struct aa_wpp *w, const uint8_t *b, size_t n);

/* Tells the protocol that time has passed. The endpoint and the credentials go
 * out when the phone has said something, or when it stays quiet for too long.
 * Call it from the thread that reads the channel. */
void aa_wpp_tick(struct aa_wpp *w);

/* Whether the setup information has gone out and the phone has answered. */
int aa_wpp_is_ready(const struct aa_wpp *w);

#endif
