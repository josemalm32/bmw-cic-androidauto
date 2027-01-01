"""Host checks for the CIC controls and user-facing progress text."""
from pathlib import Path
import subprocess
import tempfile
import xml.etree.ElementTree as ET

plugin = Path(__file__).resolve().parents[1] / "src/plugin"
xml = ET.parse(plugin / "AAPlugin.xml")
controls = xml.findall(".//radiobutton")
assert [(c.get("action"), c.get("model"), c.get("textModel")) for c in controls] == [
    ("189", "246", "243"), ("204", "247", "244"), ("191", "248", "245"),
    ("212", "254", "242"),
    ("197", "232", "250"), ("198", "233", "251"), ("199", "234", "252"), ("200", "235", "253")]
for i in range(4):     # the choice first, then back to the main page
    steps = list(xml.find(f".//combinedAction[@id='{197 + i}']/actions"))
    assert [(s.tag, s.get("target")) for s in steps] == [("raAction", None), ("hmiAction", "10")]
    assert steps[0].get("id") == str(192 + i)
page = xml.find(".//hmiState[@id='20']")
assert [c.get("text") for c in page.iter("radiobutton")] == ["Auto (car)", "Auto (phone)", "Day", "Night"]
assert xml.find(".//hmiAction[@id='196']").get("target") == "20"
assert xml.find(".//hmiState[@id='10']//button[@action='196']").get("model") == "249"
ids = [e.get("id") for tag in ("actions", "models", "hmiStates", "events") for e in xml.find(f".//{tag}").iter()
       if e.get("id") and e.tag != "property"]
assert len(ids) == len(set(ids))

# The ids of the code and the ids of the XML must be the same: the plugin sets
# the models of the buttons by number, and a number that points at another
# model is a label on the wrong button.
import re
hdr = (plugin / "aap_app.h").read_text(encoding="utf-8")
def const(name):
    m = re.search(r"\b%s\s*=\s*(\d+)" % name, hdr)
    assert m, name
    return m.group(1)
for action, model in (("ACTION_AUDIO", "MODEL_AUDIO_ON"), ("ACTION_LOGS", "MODEL_LOGS_ON"),
                      ("ACTION_AUTO", "MODEL_AUTO_ON"), ("ACTION_WLAN", "MODEL_WLAN_ON")):
    b = xml.find(f".//radiobutton[@action='{const(action)}']")
    assert b is not None, action
    assert b.get("model") == const(model), action
first = int(const("MODEL_BTN_FIRST"))
for i, action in enumerate(("ACTION_AUDIO", "ACTION_LOGS", "ACTION_AUTO")):
    b = xml.find(f".//radiobutton[@action='{const(action)}']")
    assert b.get("textModel") == str(first + 3 + i), action
wl = xml.find(f".//radiobutton[@action='{const('ACTION_WLAN')}']")
assert wl.get("textModel") == const("MODEL_WLAN_TEXT")
for c in controls:
    assert xml.find(f".//raBoolModel[@id='{c.get('model')}']") is not None
    assert xml.find(f".//raDataModel[@id='{c.get('textModel')}']") is not None
assert xml.find(".//label").get("model") == "186"
src = (plugin / "AAPlugin.cpp").read_text(encoding="utf-8")
code = """
#include <cassert>
#include "aap_i18n.h"
""" + src[src.index("static unsigned int str_eq"):src.index("static void copy_str")] + src[
    src.index("static bool status_prefix"):src.index("static void aa_poll_body();")
] + """
int main() {
    g_lang = aap_lang_from_cic(4);
    assert(str_eq(tr("AA Audio"), "Audio AA"));
    assert(str_eq(tr("Logging"), "Registro"));
    assert(str_eq(tr(startup_step("starting...",0,0,0)), "Arrancando AA 10%"));
    assert(str_eq(tr(startup_step("AA: connect the phone (9 s)",0,0,0)), "Esperando móvil 20%"));
    assert(str_eq(tr(startup_step("AA: TLS handshake",0,0,0)), "Conectando móvil 30%"));
    const char *video = "AA: video 60 frames 0 KB";
    assert(str_eq(tr(startup_step(video,0,0,0)), "Preparando vídeo 50%"));
    assert(str_eq(tr(startup_step(video,0,1,0)), "Preparando música 70%"));
    assert(str_eq(tr(startup_step(video,0,0,1)), "Abriendo AA 90%"));
    assert(str_eq(tr(startup_step(video,1,1,1)), "AA conectado 100%"));
    assert(str_eq(tr(startup_step("AA: resetting the phone's USB",1,1,1)), "Reconectando móvil"));
    /* car log, C13 B1009-500-1019C set to Dutch: mmi.language 8 */
    g_lang = aap_lang_from_cic(8);
    assert(str_eq(tr("Connect"), "Verbinden"));
    g_lang = aap_lang_from_cic(7);
    assert(str_eq(tr("Connect"), "Verbinden"));
    g_lang = aap_lang_from_cic(18);
    assert(str_eq(tr("Connect"), "Połącz"));
    assert(str_eq(tr(startup_step("starting...",0,0,0)), "Uruchamianie AA 10%"));
    g_lang = aap_lang_from_cic(14);
    assert(str_eq(tr("Connect"), "Подключить"));
    assert(str_eq(tr(startup_step("starting...",0,0,0)), "Запуск AA 10%"));
    g_lang = aap_lang_from_cic(15);
    assert(str_eq(tr("Connect"), "Connecter"));
    g_lang = aap_lang_from_cic(16);
    assert(str_eq(tr("Connect"), "Conectar"));
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "progress.exe"
    subprocess.run(["g++", "-std=c++98", "-I", plugin, "-x", "c++", "-", "-o", exe],
                   input=code.encode(), check=True)
    subprocess.run([exe], check=True)
print("PASS CIC indicators, Spanish progress, Bluetooth and reconnect")
