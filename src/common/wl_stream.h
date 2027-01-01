/*
 * A reliable, ordered byte stream: the seam between protocol code and whatever
 * carries the bytes (Bluetooth RFCOMM, a TCP socket, a virtio-serial port).
 * The implementation is wired/ (the carkit service's TLS stream).
 */
#ifndef WL_STREAM_H
#define WL_STREAM_H

#include <stddef.h>
#include <stdint.h>

struct wl_stream {
    /* Reads up to len bytes. Waits at most timeout_ms (negative = forever).
     * Returns the byte count, 0 on timeout, -1 if the stream failed or closed. */
    int (*read)(struct wl_stream *s, uint8_t *buf, size_t len, int timeout_ms);
    /* Writes all len bytes. Returns 0, or -1 if the stream failed or closed. */
    int (*write)(struct wl_stream *s, const uint8_t *buf, size_t len);
    /* Unblocks readers and releases the stream. Safe from another thread. */
    void (*close)(struct wl_stream *s);
};

#endif
