"""The search for the dongle, and the two words it can fail with.

The log of a tester (AALOGS/client) shows the USB stack of a CIC that has just
booted answering about 45 s after the start. Until then usbd_connect() gives up
after its connect_wait (5 s), and the helper used to report that as a dongle
missing from the port — a different failure, with a different cause and a
different thing for the user to do.

The rule has three halves. The search asks for the stack again until its
deadline instead of giving up on the first answer, and when the stack never
came up the helper says so: the reason is its own, and the page says the USB
stack is not up, not that the dongle is missing. And the Bluetooth interface of
the dongle, which io-usb can hold busy for a moment while it enumerates a
dongle that has just appeared (AALOGS/21, attach rc=16 EBUSY), is asked for
again before the open gives up: a helper without it can never start a session.

None of this can run on a host: it needs io-usb. What is held here is the
wiring, read from the sources, and the words: every reason the helper can
write has a text of the page, and every text has its row of translations.
"""
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
USB_C = (ROOT / "src/wireless/usb_rtl8821cu_qnx.c").read_text()
USB_H = (ROOT / "src/wireless/usb_rtl8821cu_qnx.h").read_text()
HELPER = (ROOT / "src/wireless/aawireless.c").read_text()
LINK = (ROOT / "src/common/aa_wlan_link.h").read_text()
PLUGIN = (ROOT / "src/plugin/AAPlugin.cpp").read_text()
I18N = (ROOT / "src/plugin/aap_i18n.h").read_text()

# 1. The stack is asked for inside the deadline loop, not before it: the first
#    answer of a CIC that has just booted is "not there yet", not "no dongle".
opened = USB_C[USB_C.index("struct wl_rtl_qnx *wl_rtl_qnx_open(int64_t"):
               USB_C.index("struct wl_rtl_qnx *r = calloc")]
loop_at = opened.index("while (now_ms() < deadline_ms")
assert "conn_get()" not in opened[:loop_at], "the stack is asked for before the wait starts"
assert re.search(r"if \(!stack_up\)\s*\{\s*if \(conn_get\(\) != 0\)\s*\{[^}]*sleep_ms\(200\);"
                 r"\s*continue;", opened), "the wait does not ask again when the stack is not up"

# 2. When the stack never answered, the open says which failure it was and the
#    driver can be asked: the helper must not turn it into a missing dongle.
never = opened[opened.rindex("if (!stack_up) {"):]
assert "g_fail_no_usb = 1;" in never[:never.index("return NULL")], \
    "the failure of the stack is not remembered"
assert "int wl_rtl_qnx_fail_no_usb(void)" in USB_C, "there is no way to ask for the failure"
assert "int wl_rtl_qnx_fail_no_usb(void)" in USB_H, "the question is not declared"

# 3. The helper asks, and the two failures get their two reasons. The exit
#    code stays the same: a stack late from the boot is not a broken setup.
helper = HELPER[HELPER.index("qnx = wl_rtl_qnx_open("):]
helper = helper[:helper.index("/* The access point, the address service")]
assert "wl_rtl_qnx_fail_no_usb()" in helper, "the helper does not ask why the open failed"
assert "AA_WLAN_FAIL_NO_USB" in helper and "AA_WLAN_FAIL_NO_DONGLE" in helper, \
    "the two failures do not get their two reasons"

# 3b. The Bluetooth interface is asked for again, and a Bluetooth that never
#     opens fails the open: a helper without it can never start a session, and
#     the supervisor must get a dead helper to restart, not a healthy one that
#     can do nothing (AALOGS/21: BT=absent, the page said "waiting for the
#     phone" for eighty-five seconds).
open_full = USB_C[USB_C.index("struct wl_rtl_qnx *wl_rtl_qnx_open(int64_t"):
                  USB_C.index("void wl_rtl_qnx_close(struct wl_rtl_qnx *r)")]
bt = open_full[open_full.index("if (has_bt) {"):open_full.index("attached RTL8821CU")]
assert "bt_drop(r);" in bt, "a try that did not open is not let go before the next"
assert re.search(r"for \(int attempt = 0;\s*\(attempt < BT_ATTACH_TRIES\).*?sleep_ms\(200\)", bt, re.S), \
    "the Bluetooth attach is not asked for more than once"
never = bt.index("if (!r->bt.send_cmd) {")
assert "g_fail_bt = 1;" in bt[never:bt.index("} else {", never)], \
    "the Bluetooth failure is not remembered"
assert "g_fail_bt = 1;" in bt[bt.index("} else {", bt.index("if (has_bt) {")):], \
    "a dongle without a Bluetooth interface does not fail the open"
assert "int wl_rtl_qnx_fail_bt(void)" in USB_C and "int wl_rtl_qnx_fail_bt(void)" in USB_H, \
    "the Bluetooth failure cannot be asked about"
btb = HELPER[HELPER.index("wl_rtl_qnx_fail_bt() != 0) {"):
             HELPER.index("wl_rtl_qnx_fail_no_usb() != 0) {")]
assert "AA_WLAN_FAIL_BT" in btb and "return AA_WLAN_EXIT_RADIO;" in btb, \
    "the Bluetooth failure is not shown, or does not make the helper end"
after = HELPER[HELPER.index("qnx = wl_rtl_qnx_open("):]
assert re.search(r"link_state\(AA_WLAN_FAILED\);\s*return AA_WLAN_EXIT_NO_DONGLE;", after), \
    "the stack failure does not keep the short wait"

# 4. Every reason has its words on the page, and every text its translations.
reasons = re.findall(r"AA_WLAN_FAIL_(\w+)\s*=\s*\d+", LINK)
texts = dict(re.findall(r'case AA_WLAN_FAIL_(\w+):\s*return "([^"]+)";', PLUGIN))
keys = set(re.findall(r'AAP_ROW\("([^"]+)"', I18N))
assert "NO_USB" in reasons, "the new reason is not in the link header"
for reason in reasons:
    if reason == "NONE":
        assert reason not in texts, "no failure needs no text"
        continue
    assert reason in texts, "AA_WLAN_FAIL_%s has no text on the page" % reason
    assert texts[reason] in keys, "%r has no row of translations" % texts[reason]

# 5. The two lines that make the next car log tell its own story: one summary
#    at radio-up that names a missing capability, and one report for a phone
#    that joined the access point and never opened the projection.
assert "the radio is ready: WLAN ok, Bluetooth %s" in HELPER, "there is no summary of the radio"
assert '(bt != NULL) ? "ok" : "MISSING"' in HELPER, "the summary cannot say that Bluetooth is missing"
assert "cfg.on_sta_authorized = on_phone_on_ap;" in HELPER, "the phone joining the access point is not seen"
assert "cfg.on_sta_disconnected = on_phone_left_ap;" in HELPER, "the phone leaving the access point is not seen"
serve = HELPER[HELPER.index("static int helper_serve("):HELPER.index("int main(")]
assert re.search(r"if \(fd != WL_SOCK_ACCEPT_TIMEOUT\) \{.*?\}\s*phone_wait_report\(\);", serve, re.S), \
    "the wait for the projection is never reported"
assert "waited >= 10000" in HELPER and "has not opened the projection" in HELPER, \
    "the report has no bound, or nothing to say"

print("PASS the dongle search: it waits for the stack, and every failure has its words")
