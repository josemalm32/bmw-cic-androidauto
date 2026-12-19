#!/usr/bin/env python3
"""Check the USB stick settings for AAPlugin and say who can change each one.

Before the car:
    python tools/check_install_settings.py out/usb

After the car has written AASETTINGS.TXT:
    python tools/check_install_settings.py /path/to/stick
"""
import sys
from pathlib import Path

PAYLOAD = (
    'AAPlugin.so', 'AAPlugin.xml', 'AAPlugin.manifest',
    'libcicaa.so', 'cicaalive', 'dspload',
)

WHO = {
    'stick_payload': 'Copy the usb folder contents to the stick. The installer cannot create a missing payload.',
    'head_unit_certificate': 'Add your own AAHU.CRT and AAHU.KEY. The installer only copies them.',
    'installed_certificate': 'The USB installer copies the certificate from the stick.',
    'plugin_files': 'The USB installer writes Plugins/AAP.',
    'hdd_runtime': 'The USB installer writes /mnt/hbdebug/aap.',
    'hmi_profile': 'After the menu appears, the plugin records the matched HmiMain. An unknown build needs a flash dump and tools/hmi_profile.py.',
    'REMOTE_HMI': 'E-series: NCS Expert over K+DCAN. F-series: E-Sys or BimmerCode expert over ENET. Module CIC or HU_CIC. Set aktiv. The USB installer only reads this.',
    'A4A': 'Not required for this plugin.',
    'TERMINAL_UI': 'Not required for this plugin.',
    'SVS': 'Not required to install or to show the menu. Change it only if microphone logs show that need.',
    'MIC_OVER_MOST': 'Leave the factory value. It is not an install setting.',
}


def stick_report(root: Path) -> int:
    bad = 0
    print(f'STICK {root}')
    if not (root / 'copie_scr.sh').is_file():
        print('MISSING copie_scr.sh  who=build.py or the release zip')
        bad += 1
    else:
        print('OK copie_scr.sh')
    for name in PAYLOAD:
        path = root / 'AAP' / name
        if path.is_file():
            print(f'OK AAP/{name}')
        else:
            print(f'MISSING AAP/{name}  who=build.py or the release zip')
            bad += 1
    crt = (root / 'AAHU.CRT').is_file()
    key = (root / 'AAHU.KEY').is_file()
    if crt and key:
        print('OK AAHU.CRT and AAHU.KEY  needed to connect, not to copy plugin files')
    else:
        print('MISSING AAHU.CRT or AAHU.KEY  who=car owner  needed to connect, not to copy plugin files')
    print('WHO REMOTE_HMI  E-series NCS Expert / K+DCAN; F-series E-Sys or BimmerCode expert / ENET; value aktiv')
    print('WHO install trigger  F-series: plug the stick into the glovebox after the CIC has started')
    return bad


def settings_report(path: Path) -> int:
    text = path.read_text(errors='replace')
    print(f'SETTINGS {path}')
    block = 0
    result = ''
    for line in text.splitlines():
        print(line)
        if line.startswith('SETTING '):
            parts = dict(item.split('=', 1) for item in line.split()[2:] if '=' in item)
            name = line.split()[1]
            value = parts.get('value', '')
            need = parts.get('need', '')
            if name == 'REMOTE_HMI' and value != 'aktiv':
                block += 1
                print('  ' + WHO['REMOTE_HMI'])
            elif name in ('stick_payload', 'plugin_files', 'hdd_runtime') and value == 'no':
                block += 1
                print('  ' + WHO.get(name, ''))
            elif name == 'head_unit_certificate' and value == 'no' and need == 'connect':
                print('  ' + WHO[name])
        elif line.startswith('RESULT '):
            result = line.split(' ', 1)[1]
    if result:
        print(f'NEXT {result}')
    return block


def main() -> int:
    root = Path(sys.argv[1] if len(sys.argv) > 1 else 'out/usb')
    if not root.is_dir():
        print(f'No stick folder: {root}')
        return 2
    bad = stick_report(root)
    settings = root / 'AASETTINGS.TXT'
    if settings.is_file():
        bad += settings_report(settings)
    else:
        print('AASETTINGS.TXT is written by the CIC installer after the stick has run.')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
