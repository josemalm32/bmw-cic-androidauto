"""The link between the wireless helper and the Android Auto session.

The helper holds the TCP connection to the phone; the session runs in another
process. The bytes travel through two rings in shared memory, one each way.

The test checks that the bytes arrive in order, that a ring that is full says so,
and that the rings work when the data wraps around the end of the buffer.
"""
from pathlib import Path
import subprocess
import tempfile

src = Path(__file__).resolve().parents[1] / "src"

code = r"""
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include "aa_wlan_link.h"

int main(void)
{
    /* The shared memory, as the two processes would map it. */
    uint8_t *mem = calloc(1, AA_WLAN_BYTES);
    aa_wlan_hdr *h = (aa_wlan_hdr *)mem;
    uint8_t buf[4096];
    uint32_t i;

    assert(mem);
    h->magic = AA_WLAN_LINK_MAGIC;
    h->size = AA_WLAN_BYTES;

    /* 1. The helper writes, the session reads. */
    for (i = 0; i < 1000; i++)
        buf[i] = (uint8_t)(i & 0xff);
    assert(aa_wlan_room(&h->rx) == AA_WLAN_RING_SIZE);
    aa_wlan_ring_write(&h->rx, aa_wlan_rx_data(h), buf, 1000);
    assert(aa_wlan_pending(&h->rx) == 1000);
    assert(aa_wlan_room(&h->rx) == AA_WLAN_RING_SIZE - 1000);
    {
        uint8_t out[2000];
        uint32_t got = aa_wlan_ring_read(&h->rx, aa_wlan_rx_data(h), out, sizeof out);
        assert(got == 1000);
        for (i = 0; i < 1000; i++)
            assert(out[i] == (uint8_t)(i & 0xff));
    }
    assert(aa_wlan_pending(&h->rx) == 0);
    assert(aa_wlan_room(&h->rx) == AA_WLAN_RING_SIZE);

    /* 2. The other way is a different ring. */
    aa_wlan_ring_write(&h->tx, aa_wlan_tx_data(h), buf, 10);
    assert(aa_wlan_pending(&h->tx) == 10);
    assert(aa_wlan_pending(&h->rx) == 0);

    /* 3. A ring that wraps around the end of the buffer. */
    {
        uint8_t *data = aa_wlan_rx_data(h);
        uint8_t out[4096];
        uint32_t got, off;
        /* Put the cursors near the end, so the next write wraps. */
        off = AA_WLAN_RING_SIZE - 10;
        h->rx.wpos = off;
        h->rx.rpos = off;
        for (i = 0; i < 100; i++)
            buf[i] = (uint8_t)(0xa0 + (i & 0x0f));
        aa_wlan_ring_write(&h->rx, data, buf, 100);
        assert(aa_wlan_pending(&h->rx) == 100);
        got = aa_wlan_ring_read(&h->rx, data, out, sizeof out);
        assert(got == 100);
        for (i = 0; i < 100; i++)
            assert(out[i] == (uint8_t)(0xa0 + (i & 0x0f)));
    }

    /* 4. A ring that is full says so, and the reader frees it again. */
    {
        uint32_t chunk = 4096;
        uint32_t written = 0;
        while (written + chunk <= AA_WLAN_RING_SIZE) {
            aa_wlan_ring_write(&h->rx, aa_wlan_rx_data(h), buf, chunk);
            written += chunk;
        }
        assert(aa_wlan_pending(&h->rx) == written);
        assert(aa_wlan_room(&h->rx) == AA_WLAN_RING_SIZE - written);
        {
            uint8_t out[8192];
            uint32_t got = aa_wlan_ring_read(&h->rx, aa_wlan_rx_data(h), out, sizeof out);
            assert(got == 8192);
        }
        assert(aa_wlan_room(&h->rx) == AA_WLAN_RING_SIZE - written + 8192);
    }

    /* 5. The size of the file matches the header. */
    assert(h->size == AA_WLAN_BYTES);
    assert(sizeof(aa_wlan_hdr) + 2u * AA_WLAN_RING_SIZE == AA_WLAN_BYTES);

    free(mem);
    printf("aa_wlan_link: the rings carry the bytes in order\n");
    return 0;
}
"""


def main():
    with tempfile.TemporaryDirectory() as td:
        td = Path(td)
        (td / "main.c").write_text(code, encoding="utf-8")
        exe = td / "t"
        r = subprocess.run(
            ["gcc", "-std=gnu99", "-Wall", "-Wextra", "-g", "-O1",
             "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
             "-fno-sanitize-recover=all",
             "-o", str(exe), str(td / "main.c"),
             "-I", str(src / "common")],
            capture_output=True, text=True)
        if r.returncode:
            print(r.stderr)
            return 1
        r = subprocess.run([str(exe)], capture_output=True, text=True,
                           env={"ASAN_OPTIONS": "detect_leaks=1", "PATH": "/usr/bin:/bin"})
        print((r.stdout + r.stderr).strip())
        return r.returncode


if __name__ == "__main__":
    raise SystemExit(main())
