"""Every action of the plugin's page must be registered with the HMI.

The plugin's page (AAPlugin.xml) names the actions it offers. The loader
registers a handler for each of them with the HMI, and the HMI drops an action
it has no handler for: the button is on the page and pressing it does nothing,
with no error anywhere. The test reads the XML and the loader and compares.
"""
from pathlib import Path
import re
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]
PLUGIN = ROOT / "src/plugin"

xml = ET.parse(PLUGIN / "AAPlugin.xml").getroot()

# the actions of the page: the raAction elements of the <actions> section, not
# the inner action of a combined action (the combined action sends it itself)
inner = set()
for combined in xml.iter("combinedAction"):
    for action in combined.iter("raAction"):
        inner.add(int(action.get("id")))
section = xml.find(".//actions")
# the action of the AA screen (the terminal UI) is the HMI's own
terminal = xml.find(".//terminalUI")
own = {int(terminal.get("action"))} if terminal is not None else set()
actions = {int(a.get("id")) for a in section.findall("raAction")} - inner - own

# the ids of the constants of aap_app.h
header = (PLUGIN / "aap_app.h").read_text(encoding="utf-8")
constants = {}
for name, value in re.findall(r"\b(ACTION_[A-Z_]+)\s*=\s*(\d+)", header):
    constants[name] = int(value)

# the handlers the loader registers
loader = (PLUGIN / "loader.cpp").read_text(encoding="utf-8")
registered = set()
for name, offset in re.findall(r"install<\s*([A-Z_0-9]+)\s*(?:\+\s*(\d+))?\s*>", loader):
    if name not in constants:
        raise SystemExit("the loader registers %s, which is not in aap_app.h" % name)
    registered.add(constants[name] + int(offset or 0))

missing = sorted(actions - registered)
if missing:
    for action in missing:
        name = [n for n, v in constants.items() if v == action]
        raise SystemExit(
            "the page has the action %s (%s) and the loader does not register it: "
            "the HMI would drop it and the button would do nothing"
            % (action, ", ".join(name) or "no constant"))
if not actions:
    raise SystemExit("no actions in the XML: the test would pass on nothing")

print("PASS %d actions of the page, %d registered with the HMI"
      % (len(actions), len(registered & actions)))
