/*
 * Minimal Bluetooth SDP server & client:
 *   - Server advertises the Android Auto accessory UUID 4de17a00-52cb-11e6-bdf4-
 *     0800200c9a66 on RFCOMM channel BT_SDP_AA_SERVER_CH (20), with L2CAP/RFCOMM
 *     as its protocol and SPP 0x1101 as its profile. The service class list
 *     holds the accessory UUID and nothing else: the phone's stack compares
 *     the UUIDs of a record by their length. This is the record the phone
 *     searches for to find a head unit that speaks wireless Android Auto.
 *   - Server advertises the iAP2 accessory UUID 00000000-deca-fade-deca-deafdecacaff
 *     on RFCOMM channel 19, which the CarPlay port used.
 *   - Client queries the iPhone's iAP2 service UUID
 *     00000000-deca-fade-deca-deafdecacafe and extracts its RFCOMM channel.
 */
#ifndef BT_SDP_H
#define BT_SDP_H

#include <stddef.h>
#include <stdint.h>

/* The hands-free service of the head unit: the phone pairs it, and the Android
 * Auto app of the phone watches the state of the profile. */
#define BT_SDP_HFP_SERVER_CH 21u
#define BT_SDP_AA_SERVER_CH 20u

/* Accessory UUID (00000000-deca-fade-deca-deafdecacaff) &
 * iPhone UUID    (00000000-deca-fade-deca-deafdecacafe). */

/* The Android Auto accessory UUID: 4de17a00-52cb-11e6-bdf4-0800200c9a66.
 * The phone looks for it in the SDP records of the devices around it. */
extern const uint8_t BT_UUID_AA_ACCESSORY[16];

/* Handles an incoming SDP request PDU from the remote phone and writes an SDP
 * response PDU into out. Returns response length (> 0) or 0 on malformed PDU. */
size_t bt_sdp_server_handle(const uint8_t *req, size_t req_len, uint8_t *out, size_t out_cap);

/* Parses an SDP ServiceSearchAttributeResponse (0x07) and extracts the RFCOMM
 * channel (1..30) associated with Protocol UUID 0x0003.
 * Returns channel (1..30), or -1 if not found / error. */
int bt_sdp_client_parse_rfcomm_ch(const uint8_t *rsp, size_t rsp_len);

#endif
