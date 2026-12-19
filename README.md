# AAPlugin: Android Auto for BMW CIC HIGH

Native HMI plugin that runs **wired Android Auto** on the screen of a BMW with a
**CIC HIGH** head unit (SuperH SH4, QNX 6.3.2). No extra hardware: it uses the CIC's
own video DSP (TI DM642) for decoding, the car's audio path and the iDrive controller.

> [Versión en español](README.es.md)

## Status

| Feature | Status |
|---|---|
| AA connection over USB (AOA + TLS) | ✅ |
| Video on screen (800x480 → 960x480 centred) | ✅ |
| AA audio (music, navigation, system) through the car speakers | ✅ (AAC decoded on the DSP) |
| iDrive: rotary, push, 4 directions, back | ✅ |
| Leave / return to AA (MENU, Back, AA exit icon) | ✅ |
| Phone calls | via the car's Bluetooth (HFP), as usual |
| Microphone / Assistant / voice search | ✅ in 1.1.2 (FACBMIC, channel 7, audio connection 0x31). Car-tested on E9x C16A. Not car-tested on F01 yet. Default BT Audio is the tested mic mode; Google Assistant with AA Audio is untested |
| HUD / cluster guidance arrows | ❌ not implemented. Navigation Status events are logged; HUD drawing waits for a native F01 capture |
| Full screen 1280x480 | ❌ DSP limit (see [docs/ARQUITECTURA.md](docs/ARQUITECTURA.md)) |

Known issues: occasional short audio cuts or video freezes when the DSP is at 100%
(maps with a lot of movement), and about 0.5 s of latency.

## Compatibility

* **Only CIC HIGH with CIC software version C1A or C16A.** A 2011 F01 with Navigation
  Professional (SA609) is CIC High, not NBT. NBT replaced CIC on the F01 from 7/12.
  BimmerCode on that car must show **HU_CIC**. If it shows **HU_NBT**, stop.
  The plugin calls internal HmiMain functions at fixed addresses; before using them
  it compares their code against signatures. Known HmiMain builds
  (`src/plugin/iba_profiles.h`):
  * 9283417A, tested on an E9x (the addresses in the source are for this build);
  * `CIC_L6_1107_Release B1107-501-1121A Build 11`, tested on an E60 LCI;
  * `CIC_L6_1103_Release B1103-500-1048A Build 43` (CIC software C16A, E9x LCI): tested
    in the car with the release 1.0 binary patched to these addresses; the skip-key
    addresses and the profile built from source are not tested yet;
  * `B1107-501-1123B` Build 14 Rev 58870 (F10, 2011-06-06);
  * `B1107-501-1123Q` Build 41 Rev 71363 (F10). Car-tested on an F10. Code matches
    F30 `1123S`; the data shift is `+0x7bc`, so the F30 profile does not match;
  * `B1107-501-1123S` Build 46 Rev 76617 (F30, latest CIC L6 1107).

  A 2011 F01 can be running `1123B`, `1123L` Build 43 Rev 66473, `1123Q`, or `1123S`,
  depending on the last CIC update. `1123L` Build 43 has no dump and no profile.
  Do not reuse a Japan E92 `1123L` Build 32 result: that binary matched E9x
  `9283417A`, and it is a different build. If your HmiMain is another build, the
  plugin still shows the menu when it loaded, then touches nothing and shows
  "HmiMain distinto: no compatible"; see [Other HmiMain builds](#other-hmimain-builds).
* DSP image `dvd_dm642.bin` of 2363004 bytes (the one shipped with that firmware).
  The installer checks the exact bytes before patching.
* NBT / EVO / CIC MID are not supported.

## F01 CIC navi

The USB install can succeed while **Multimedia** has no **Android Auto** entry.
That means HmiMain never loaded `AAPlugin.so`. A wrong HmiMain still shows the
menu, then reports a different HmiMain.

1. Confirm the head unit is CIC High / SA609. Glovebox USB is the map and script
   port. Center-console USB is optional and is not that port.
2. Use a FAT32 stick under the 500 mA glovebox limit. Start the car, wait until
   the CIC has fully started, then plug the stick into the glovebox. On F-series
   a stick already inserted at boot is not run. The older "restart with the stick
   inserted" text is the E-series path.
3. If the install finished and the menu entry is still missing, back up HU_CIC
   coding, then set `HU_CIC` → HMI 3000 → `REMOTE_HMI` = `aktiv` (`0x01`) with
   BimmerCode expert mode or E-Sys over an **ENET** cable. Values are
   `nicht_aktiv` `0x00`, `aktiv` `0x01`, `restricted` `0x02`. Reboot the CIC so
   HmiMain rescans `Plugins/AAP`. F-series coding does not use the E-series
   K+DCAN path. BimmerCode’s public F01 preset list does not expose `REMOTE_HMI`.
   `A4A`, `TERMINAL_UI`, `6NR`, and FSC `0x9C` are not required for this plugin.
   The USB installer does not write coding.
4. Read `AAINSTALL.TXT` and `AASETTINGS.TXT` on the stick. The settings report
   lists each install value and who can change it. On the computer:
   `python tools/check_install_settings.py` with the stick path. The USB
   installer can copy plugin files and the certificate. `REMOTE_HMI` is changed
   by NCS Expert on E-series, or by E-Sys / BimmerCode expert on F-series.
5. After the menu appears, Connect the phone on the same glovebox USB. If the
   status is a different HmiMain, dump flash read-only and add a profile with
   `tools/hmi_profile.py` before changing video, microphone, or HUD code.
   `1123L` Build 43 needs that dump. The F01 screen is 1280x480, the same size
   as F10/F30; use **Full screen 8:3** only if the default E-series geometry is
   wrong.
6. Microphone check, after Connect works: confirm native BMW voice control and a
   Bluetooth call first. Leave `MIC_OVER_MOST` at the factory value. Enable logs,
   press the steering-wheel voice button, start a Maps route, and collect
   `AALOGS`. A pass is `keys voice button hook 1`, `speech: request 0x31`,
   non-zero `MICDBG` peaks, channel 7 acks, and audible navigation voice.
   Do not change `SVS` as the first step. The 1.1.3 `FABNavi` / `0x58` speech
   path is not used here.
7. HUD arrows are not drawn yet. With logs on and a phone route running,
   `cicaa.log` should show `AA nav` status, turn, and distance lines. HUD
   drawing waits until a native F01 guidance session has been captured.
   Native BMW HUD guidance and Check Control must keep working with Android
   Auto disconnected.

## Using it in the car

**Multimedia → Android Auto** shows a page with:

* **Conectar Android Auto** (connect): starts AA. Plug the phone into the USB port;
  AA appears after a few seconds. The iDrive rotary, push and directions go to the
  phone. **MENU** or **Volver** (back) return to the car UI without closing AA;
  pressing *Conectar* again brings AA back.
* **Logs ON/OFF**: enables or disables logging. **By default nothing is written
  anywhere.** With logs ON, files go to `/mnt/hbdebug/aap/logs/`; the next time the
  CIC boots with the install stick plugged in, they are copied to the stick
  (`AALOGS/`) and deleted from the CIC.
* **Estado** (status): one line describing what is happening.

Status texts follow the language set on the CIC (read from the HMI when the page
opens and on every button press): English, Spanish, German, French, Italian, Dutch
and Portuguese; any other language uses English. Button labels (fixed in the XML)
stay in English. Language detection needs the MMI proxy addresses of the HmiMain
build: known for E9x (9283417A); on other profiles the texts stay in English until
those addresses are added.

## Installation

1. Build it (see below) or download a release; you get a `usb/` folder.
2. Copy **the contents** of `usb/` to the root of a FAT32 USB stick:
   `copie_scr.sh` and the `AAP/` folder.
3. Add **your own Android Auto head-unit certificate** (PEM) to the stick root as
   `AAHU.CRT` and `AAHU.KEY`. **It is not part of this project**; without it the
   phone rejects the connection.
4. On F01, F10, and F30 CIC, start the car, wait until the CIC has fully started,
   then plug the stick into the **glovebox** USB. The CIC runs `copie_scr.sh` when
   the stick is inserted after it has started; a stick already in at boot is
   ignored. The older E-series path is to insert the stick and restart the CIC.
5. The installer copies only what changed and **reboots the CIC by itself** only if
   it installed something. It leaves `AAINSTALL.TXT` and `AASETTINGS.TXT` on the stick.
   `python tools/check_install_settings.py` reads those reports and says who can
   change each setting.
6. Remove the stick. The phone later uses the same glovebox USB port.

What gets installed:

| Where | Files |
|---|---|
| Flash `/mnt/EFS_RO/Hmi/data/ro/Plugins/AAP/` | `AAPlugin.so`, `AAPlugin.xml`, `AAPlugin.manifest` |
| Disk `/mnt/hbdebug/aap/` | `libcicaa.so`, `cicaalive`, `dspload`, `hu.crt`, `hu.key`, `dvd_dm642_aa.bin` |

* `dvd_dm642_aa.bin` is **generated in the car** from its own DSP image (no BMW
  firmware is distributed, and it is not part of the build output). The original
  image in flash is never modified: the plugin swaps it in RAM only, and every CIC
  reboot restores the original.
* If the old development plugin is found (`Plugins/CMD` with `CicMenuDemo.so`), it
  is copied to the stick (`AALEGACY/`) and removed.

The ready-made `AAPlugin-<version>-usb.zip` from the GitHub Releases page contains
the same `usb/` content.

To update, repeat the steps with the new version. To uninstall, delete
`Plugins/AAP` (remounting the flash read-write) and `/mnt/hbdebug/aap`.

## Building

### 1. Get the source (with mbed TLS)

mbed TLS 3.6.7 (Apache-2.0) is included as a git submodule in
`third_party/mbedtls`, so the only thing you need to get on your own is the QNX
toolchain. Clone with submodules:

```bash
git clone --recursive https://github.com/josemalm32/bmw-cic-androidauto.git
cd bmw-cic-androidauto
```

If you already cloned without `--recursive`, or downloaded a zip of the code:

```bash
git submodule update --init third_party/mbedtls
```

(A GitHub "Download ZIP" does not include submodules. In that case download
mbed TLS 3.6.7 from <https://github.com/Mbed-TLS/mbedtls/releases/tag/mbedtls-3.6.7>
and extract it so that `third_party/mbedtls/library/ssl_tls.c` exists.)

`build.py` applies our small patch in `patches/` (UTCTime with timezone in
head-unit certificates) to a copy in `out/build/`; the submodule is never modified.

### 2. QNX toolchain

* You need **QNX Momentics Development Suite 6.3.x for Windows**, under your own
  license from QNX (BlackBerry QNX). This project does not include or distribute it.
* During installation select the **SDK** and **GPL** components, including the SH
  target. The default location is `C:\QNX630`; otherwise set `QNX_HOST` and
  `QNX_TARGET`.
* Check: `ntosh-gcc-3.3.5 --version` must print `3.3.5 (qnx-nto)` and
  `target/qnx6/shle/lib/libc.so.2` must exist.

You also need Python 3.8 or newer.

### 3. Build

```bash
python tools/build.py
```

Environment variables (optional):

| Variable | Default |
|---|---|
| `QNX_HOST` | `C:/QNX630/host/win32/x86` |
| `QNX_TARGET` | `C:/QNX630/target/qnx6` |
| `MBEDTLS_DIR` | `third_party/mbedtls` |

The result is `out/usb/` (ready for the stick), `out/AAPlugin-<version>-usb.zip`
(the same plus license files) and the binaries in `out/build/`.
The car's libraries (`libCoreFramework`, `libAppFramework`, `libdspipc`...) are not
needed: `build.py` generates link-only stubs from the symbol lists in `tools/`.

#### Including your certificate in the build

If the `certs/` folder (create it next to `tools/`) contains one `*.crt` and one
`*.key` (PEM), `build.py` copies them to the stick root as `AAHU.CRT` / `AAHU.KEY`,
so both `out/usb/` and the zip are ready to use with no manual step. If either is
missing the build still works and just reminds you to add them by hand.
`certs/` is in `.gitignore` and is never pushed, but **a zip built this way contains
your private key: do not publish it** (for example as a GitHub release).

## Layout

```
src/common/aap_paths.h        paths, switches and defaults (margins, geometry)
src/plugin/                   HMI plugin (C++): UI, iDrive, native video route, start-up
src/plugin/iba_profiles.h     address tables for HmiMain builds other than 9283417A
src/libcicaa/                 Android Auto protocol (USB/AOA, TLS, channels) -> shm rings
src/cicaalive/                process feeding the DM642 DSP (H.264 + AAC) over dspipc
src/dspload/                  DSP image patch/load, file compare, reboot
installer/copie_scr.plain.sh  installer (build.py encodes it to copie_scr.sh)
tools/build.py                builds everything and stages the USB stick
patches/                      our patch to mbed TLS (applied to a copy at build time)
third_party/mbedtls           mbed TLS 3.6.7 (git submodule)
tools/encdec_sh.py            copie_scr.sh encoding expected by the CIC
tools/hmi_profile.py          finds the plugin's addresses in another HmiMain build
tools/check_install_settings.py  checks stick settings and who can change them
installer/check_settings.plain.sh  read-only CIC settings check, run by the installer
docs/ARQUITECTURA.md          how it works inside (Spanish)
```

## Optional settings

Put any of these files in the root of the install stick: the installer copies them
to `/mnt/hbdebug/aap/` (no reboot; used from the next AA start). A file whose first
word is `default` removes that setting. The plugin itself never creates them.

* `geom.txt`: `sx sy sw sh dx dy dw dh`, video crop and on-screen rectangle. When
  present it replaces the built-in geometry of the Zoom Mode button (Normal
  `0 0 720 360 256 0 960 480`, Fullscreen `0 0 720 360 0 0 960 480`, Stretched
  `0 0 720 360 0 0 1280 480`).
* `keymap.txt`: lines `cic_key android_key` (e.g. `12 22`).
* `video.txt`: `margin_w margin_h [dpi]` asked from the phone (default `80 120 140`).
  Android Auto draws its UI in a (800 - margin_w) x (480 - margin_h) area of the
  800x480 stream. Without `video.txt` that area sits in the top-left corner; with it
  the phone centres it, so change `geom.txt` to match. Lower dpi = smaller UI, more fits.
  Margins above `600 320` or dpi outside 60-400 are ignored (defaults kept).
* `driver.txt`: `right` for right-hand drive (the Android Auto rail goes to the right);
  default left.
* `gps.txt`: `off` stops sending the CIC position to the phone (it then uses its own
  GPS). Default on: navigation follows the car's dead-reckoning position.
* `vlead_ms.txt`: video lead in ms (default 50; higher = fewer freezes, more latency).
  **Experimental:** `nopts` or `pts-1` sends video without timestamps once the DSP clock
  runs, so each frame is shown as soon as it is decoded (lowest latency, never skipped).
  Tuning from car tests: 150 ms stalls more (the DSP drops frames, `avSync: skip frame`,
  mostly on large frames when its load hits 100 %); 500 ms is smoother but laggier;
  300 ms is the default compromise. Try 250-400 for your phone.
  An optional second word `dbg100` (e.g. `300 dbg100`) raises the DSP debug level to
  100 for the first 8 s of the clock (diagnostics only, needs logs ON).

### Full screen with the right proportions

The CIC screen is 1280x480 (8:3) but the default AA area is 720x360 (2:1), shown
960x480. To fill the screen without stretching, ask the phone for an 8:3
area and scale it up. On an E60 LCI the CIC video scaler only accepts a source up to
about 600 px wide (640 is cut off on the right; 600 and below fill the screen), so:

* `video.txt`: `200 256 96` (600x224 area; dpi 96 so the AA rail and cards fit);
  With `video.txt` the phone centres its UI area, so `geom.txt` must crop it;
* `geom.txt`: `100 128 600 224 0 0 1280 480`.

It is softer (about 2.1x upscale) and lists show fewer rows, but it is edge to edge
with round icons staying round. Over telnet you can try `geom.txt` values live:
`echo "100 128 600 224 0 0 1280 480" > /mnt/hbdebug/aap/geom.txt`, then reconnect.

## Other HmiMain builds

Other builds of the C1A software contain the same HmiMain code moved by a few KB.
To support one:

1. Get its HmiMain. It is not a file on the running CIC: it lives in the second boot
   image (`memifs2 -o 0x00740000` in `/etc/starter.cfg`). Over telnet, copy the raw
   flash (read only): `cp /dev/fs0 /fs/usb0/fs0.img`. Never copy anything *to*
   `/dev/fs0*`.
2. `python tools/hmi_profile.py --extract fs0.img HmiMain` (a dump of the partition
   `/dev/fs0p2` works too)
3. `python tools/hmi_profile.py HmiMain --name "E.. ..."`: it finds the 47 code
   fingerprints (masking literal-pool addresses), resolves repeated ones with the
   shift of their neighbours, moves the data addresses by the measured data shift and
   checks every vtable by its C++ type name. It refuses to print an incomplete table.
4. Add the output to `src/plugin/iba_profiles.h`, rename its `kXlat_X` / `kSigFix_X`
   tables (e.g. `kXlatE61`, `kSigFixE61`) and add a line to `kIbaProfiles`.

If step 3 reports a fingerprint as not found or ambiguous, or a data address it cannot
check, the build is more than a shifted copy (another CIC software version). Find those
addresses by hand (disassembly, memory dump of the running HmiMain) and give each one
with `--pin 0xOLD=0xNEW`: the tool then completes the table, takes the vtables from
their symbols where the data did not move by one shift, and marks the pinned lines.
It also warns about fingerprints it took by their position; check those lines too.

At run time the plugin uses the first profile whose fingerprints all match; with
logs ON, `plugin.log` shows `HmiMain profile ...`.

Another CIC software version is more than a shift. In C16A the code moved in blocks
by different amounts (27 KB to 165 KB) and one of the 47 functions has different
code, so its fingerprint is not in that HmiMain. The C16A profile was first mapped by
hand; `hmi_profile.py` now reproduces it with three `--pin` values (`0x08d6ebbc`,
`0x08d6ed6c`, `0x091fda28`). Its `SigFix` table holds the bytes of that function in C16A.

## License

[PolyForm Noncommercial 1.0.0](LICENSE.md): free to use, study, modify and share for
any **noncommercial** purpose. Selling it, selling it pre-installed, or including it
in a paid product or service requires written permission from
[josemalm32](https://github.com/josemalm32). See [NOTICE.md](NOTICE.md) (includes
mbed TLS, Apache-2.0).

## Disclaimer

Experimental project, not affiliated with BMW or Google. It modifies the CIC flash
(plugins folder) and uses undocumented internal functions. Use at your own risk and
never operate the screen while driving.
