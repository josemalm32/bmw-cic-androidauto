# Changelog

## 1.2.0-dev

The wireless branch (`wireless-draft`). A new capability, so a new minor number.
The suffix says that it is a work in progress: it is tested in a car, not released.

### New features

- **Wireless Android Auto.** The phone finds the car over Bluetooth, joins the 5 GHz
  access point of the car and connects over TCP; the AA session then runs exactly as
  it runs over the cable. The Wi-Fi button on the plugin page starts it. Needs a
  USB Wi-Fi and Bluetooth dongle with the Realtek RTL8821CU (the TP-Link Archer
  T2UB Nano), in the glovebox port.
- **The radio stack** comes from the CarPlay port: the RTL8821CU driver, the access
  point, the Bluetooth stack, lwIP and the DHCP server.
- **The wireless helper** (`aawireless`) is a program of its own: the radio and the
  session are under different licenses, so they are two processes that talk through
  shared memory.
- **`docs/BUILDING.md`**: the two toolchains, the certificate and the commands.

### Fixes

- **The send of the wireless transport** waits for room in the shared memory when
  the phone reads slower than the session writes. It failed the session instead.
- **The send of the wireless transport** refuses to write when the phone has gone,
  as the transport of the USB cable does.
- **The helper goes with the plugin**: it held the dongle and the plugin never
  stopped it, so a second instance of the plugin found the dongle busy.
- **The helper stays up when the phone goes.** It ended with the first connection,
  the plugin still thought it was running, and the Wi-Fi button did nothing
  afterwards. The radio now waits for the next phone, and the plugin starts a new
  helper when the old one gave up.
- **The session leaves the state of the link to the helper.** It wrote that the
  phone was gone when it closed, and the helper took that for the end of the
  connection.
- **The answer to a ping carries the whole timestamp.** It was cut to 32 bits, and
  the phone would not have recognised its own ping.
- **A frame that does not fit is an error and not a silent loss.** The parser
  stayed out of step without saying so.
- **The label of the Wi-Fi button** was written to the model of the AA Audio
  button.

### Standards

- The new code is held to MISRA C:2012 as far as it is reachable in this project,
  runs under the address and undefined behaviour sanitizers, and has three fuzzers
  over the parsers that read what the phone sends.

## 1.1.4

### New features

- **HmiMain B1107-501-1123O (Build 38) and B1107-501-1123G (Build 21, by 9gga, issue 206) profiles.**
- **`dra300_packs.txt` on the stick** is installed like the other settings (AA Audio latency).
- **Day/Night page** in the plugin's menu: `Auto (car)`, `Auto (phone)`, `Day` or `Night` for Android
  Auto's theme. `Auto (car)` follows the sun at the car's position. This is now the default; the choice is sent
  again with the first picture (issues 197, 205).
- **Russian** plugin page when the CIC is set to Russian (PR 193 by orca-labs-sudo).
- **Autoconnect waits for the ignition** where the CIC reports it.
- The car's position is no longer written to the logs.
- **`INSTALL:` line** at the end of `AAINSTALL.TXT`: `OK`, or the step that stopped it.

### Performance

- **Less host CPU spent on waiting**: the thread that shows the pictures rests after each one, looks less often at
  a still picture and nearly stops once AA is closed (it kept polling until the CIC was switched off); `cicaalive`
  asks procnto for its stop file and its parent every 50-100 ms instead of at every turn.
- **`PERF` lines** (logs on) for `procnto`, the session thread, `io-usb`, the picture thread and `aadsp`.

### Fixes

- **CIC restarts some time after Android Auto was used**: the video DSP could write into memory already given back
  to the CIC when the video program ended (found in PR 215). Its page now stays reserved.
- **Music gone for about a second after each navigation prompt** (AA Audio): its connection stays when the CIC still
  lists it as playing (issues 31, 194; idea of PR 216).
- **Android Auto closed at the first pictures with some phones** (Galaxy S25): a picture larger than the video DSP takes
  (256 KB) ended the session. It is now dropped and a new one is asked for; after three of them the next connection uses
  800x480 (issues 243, 242).
- **Connection closed right after it started**: `Disconnect` pressed with no phone connected was kept and sent to the next
  session (issue 223).
- **Android Auto stayed hidden after a phone call** on cars with the CIC's own Bluetooth calls: once the telephone page
  is left, AA comes back by itself instead of waiting for Connect (issue 239).
- **Android Auto hung when the stick was plugged in with nothing to install**: the installer no longer restarts the
  video DSP then. The first run after this update still does, once (found in PR 215).
- **Phone listed but silent after a USB error**: a phone that no longer answers, not even after its USB reset, now gets
  `io-usb` restarted, once per CIC start (issue 240).
- **Wi-Fi dongle of the wireless projects in the USB port** is no longer taken for a phone (45 s lost, issue 240).
- **USB port without power**: the plugin page says `USB off: restart the CIC` instead of `Check the phone cable`
  (issue 234).
- **Microphone**: while the phone keeps it open, a refused connection is asked for again for about two minutes; the CIC
  refuses it until its speech service has started (issues 188, 222). Cars whose CIC always refuses it stay without.
- **Installer that hung at `SAVING LOGS`**: the logs are copied last, and a copy that hangs no longer stops the
  installation (issue 235).
- **Installer with the CIC's disk full**: checked before anything is written, with `CIC DISK FULL` on the screen and
  the content of `/mnt/hbdebug` in `AAINSTALL.TXT` (issues 221, 238).
- `AAINSTALL.TXT` names each file before it is written, to see where an installer stops (issue 219).
- **Empty AA page with the menu hidden** after the video program ended while AA was hidden: opening AA starts a new
  display (PR 199).
- **Voice output left open** when the session was cut while a prompt was playing (PR 203).
- **Clock changes on the CIC** (GPS, radio, set by hand) no longer cut or stretch the USB and DSP waits (PR 203).
- **Unknown DSP image**: the installer copies it to `AADUMP/dvd_dm642.bin` on the stick, as it always should have
  (PR 204). Please attach that file to your report.
- **A CIC with an unknown HmiMain** says `Different HmiMain: not compatible` instead of `Cannot communicate with the
  CIC.` The README explains how to send its copy.
- **Installer screen** also with the stick mounted outside `/fs/usb0`; the DSP image is read and written in as many
  pieces as the CIC needs; an interrupted uninstaller leaves the flash read-only again (PR 204).
- **No picture, then 800x480, when the decoder was not loaded into the DSP**: starting `dspload` is tried again and
  its error goes to `plugin.log`; the display waits for it, and 720p is allowed again once it is loaded. The search
  for `io-usb` no longer runs at the same moment.
- **Connect waited up to two minutes after the CIC started**: 5 s of calm are enough for it. Autoconnect still waits
  for 15 s.
- **No picture until Disconnect and Connect after the video DSP got stuck**: Connect, or opening AA again, reboots
  the DSP first.
- **Less CPU while receiving**: the USB data is read through the processor's cache.
- **A data record that fails its check is computed once more** before the session is given up. If it fails again,
  `cicaa.log` gets an `AA bad record` line with the record's header and counters (issues 150, 166).
- **CIC that restarted during an automatic start**: Autoconnect stays off for the next CIC start (Connect works),
  tries once more after that and pauses if it happens again. A start only counts as good once the CIC's screen
  answers.
- **iDrive on the 2010 CICs** (B1009): the keys arrive in an 8-byte parcel, now read.
- **Menu entry on the 2009 CICs** (B1003-500-0947B, B0909-500-0920E): the installer
  picks the MOST connector id by build (124 / 136). `connector.txt` still wins. An AA with 137, the id of CarPlay, moves to 136:
  delete a `connector.txt` with `137` from the stick.
- **iDrive dead when AA started during the PDC / camera view**: the AA page is opened
  again after the view.
- **MENU during the PDC / camera view** no longer loops between the menu and AA: AA
  stays hidden, Connect brings it back.
- **Black "Auto" page** after the phone's Exit, OPTION or a session end: the plugin
  page opens instead.
- **Noise near the bottom edge while the picture scrolls.**
- **Faster reconnection after a USB error**: a phone still in the session that broke gets its
  USB reset at once, instead of after two failed attempts (issue 150).
- **USB link that dies while sending** counts as a lost session: AA connects again by itself
  and restarts `io-usb` if the phone still hangs, once per CIC start (issue 138).
- **Phone that refuses the switch to accessory mode** is asked again, up to 3 times.
- **Loose cable**: a phone that comes back as a plain phone after the switch is asked again
  after 3 s, instead of 30 s of waiting.
- **Phone stuck in an old session** that keeps sending its frames: USB reset after 2 s of them.
- **Music silent at the start until the first voice prompt**: the startup refresh of the audio
  connection was skipped when the connection was built just before the picture showed.
- **DSP that never answers Start** (E60, 2363004) is rebooted like a stuck one, so the next
  session gets a fresh DSP (PR 167).
- **Quiet phone** (still picture, paused AA) is pinged every 10 s; after 60 s without any word
  the session is closed with a goodbye, so the next one is not refused.
- **io-usb restart finds io-usb where the CIC keeps it**: the path is read from the running
  io-usb, then `/sbin`, `/proc/boot`, `/usr/sbin`, `/bin` (a CIC without `/sbin/io-usb` lost USB
  until a restart). io-usb is ended with SIGKILL
  only, its controllers quiet first (SIGTERM made a hung io-usb linger); controllers left by an io-usb
  that is already gone are reset. An io-usb that cannot be ended gets its controllers' bus mastering back.
- **USB power in `cicaa.log`**: usbPowerMonitor's status every 10 s (logged when it changes) and
  at every USB error, with the port power and overcurrent bits of the EHCI and both OHCI.
- **USB errors in `cicaa.log`** show the bytes received, the time since the last data and bus events.
- **Receive path**: records decrypted in place, SH-4 assembler AES-GCM, fewer copies.
- **`aadsp` frees its dspipc handle** when it stops.
- **USB stick mounted as `/mnt/umass<id>t<part>`** (seen on an F11): the installer and the
  uninstaller now find it.
- **Uninstaller** works on CICs without `rmdir` and waits longer for the hard disk.
- **AA voice on Asian CICs (`CicHighAsnSecond`): connection 0x33 is no longer
  requested.** Those units refuse it every time (issues 44, 144). AA Audio mixes
  the voice into the music.
- **BT Audio on Asian CICs: the voice channel (ch5) is not announced**, so the phone
  can play navigation prompts and the Assistant over Bluetooth with the music.
- **A voice prompt that cannot be played is discarded.** It used to keep the voice
  "wanted" for the rest of the session, so later prompts never asked for their
  connection again.

## 1.1.3 (2026-12-22)

### New features

- **Dutch for CIC language code 8, Polish texts for code 18.** A C13 E9x
  (B1009-500-1019C) set to Dutch reports `CIC language (mmi.language)=8`; 8 now
  maps to Dutch like 7. 18 (Polish, seen in a car) now has its own column in
  `aap_i18n.h`. `tools/test_aa_progress.py` checks 7, 8, 18.

- **French for CIC language code 15, Spanish for 16.** HmiMain B1107-501-1123S
  maps the coding values franzoesisch_can to 15 and spanisch_us to 16, and its text
  files have fr-CA at 15 and es-US at 16, so Canadian French and US Spanish CICs no
  longer get English. `tools/test_aa_progress.py` checks 15 and 16.

- **F10 (CIC software B1107-501-1123Q) HmiMain profile.** Generated by
  `tools/hmi_profile.py` (47 fingerprints, no warnings, nothing pinned by hand). Code
  is at the F30 (1123S) addresses, data 0x20 lower. Car-tested: AA picture, AA Audio,
  panel skip keys; `HMI_PROFILE B1107-501-1123Q (F10 Rev 71363)`.

## 1.1.2 (2026-11-26)

Based on PR #23 (@dertechnikfrea) with review fixes. Not yet car-tested as a
source build.

### New features

- **Car microphone for the Google Assistant and audible AA voice** (channel 5
  on FABSDS via audio connection 0x31).
- **Steering-wheel voice button starts the Assistant** while AA is shown
  (C16A; the hook is skipped on builds whose handler differs).
- **Six screen modes**: Normal (CIC menu visible), Centred, Left, Right,
  Stretched, Full screen 8:3. Full screen uses its own `full_video.txt` /
  `full_geom.txt`; the user's `video.txt` / `geom.txt` are never touched.
- **Autoconnect** as a menu button, off by default (`autoconnect.on`).
- `video.txt` option `topleft`; iDrive input leaves sooner (20 ms loop);
  1 s less USB wait.

### Fixes (review of #23, incl. @0lfu)

- Busy microphone no longer leaves capture marked running.
- AA voice / navigation prompts play even when the microphone is busy.
- Microphone and 0x31 state reset when the phone drops mid-voice.
- Background thread stopped and joined before the plugin is unloaded.
- Host test build: microphone stubs.

## 1.1.1 (2026-11-25)

Changes since 1.1.0. Profile-only release: the plugin code is unchanged, so
cars that already worked on 1.1.0 behave the same.

### New features

- **E9x LCI (CIC software C16A, B1103-500-1048A) HmiMain profile**
  (@dertechnikfrea). Tested in the car.
- **F10 (CIC software B1107-501-1123B) HmiMain profile** (@patrus28). The
  steering-wheel and panel skip key hooks are not mapped for this build yet,
  so those keys do not control AA on the F10.
- **`tools/hmi_profile.py` handles another CIC software version**
  (@dertechnikfrea): `--pin` option, vtables found by symbol.

### Documentation

- Microphone, AA voice and voice-button findings for E9x LCI / C16A
  (@dertechnikfrea).
- README: the C16A profile can now be generated with `--pin`.

## 1.1.0 (2026-11-23)

Changes since 1.0.0. Most of the new features and fixes come from contributors
who tested on a BMW Z4 E89, an E60 LCI and an F30.

### New features

- **More cars supported (HmiMain address profiles).** The plugin now runs on
  the E60 LCI HmiMain (CI63F1 9273157A) and the F30 HmiMain (Rev 76617) as
  well as the E9x 9283417A (C1A). Addresses are translated per build.
  `tools/hmi_profile.py` generates a profile from an HmiMain image. When an
  alternative HmiMain is installed in `/mnt/hbuser`, the installer registers
  the plugin there too.
- **GPS from the car.** The CIC position (dead reckoning with wheel speed and
  gyro) is sent to the phone as the AA LOCATION sensor. Navigation keeps
  working in tunnels and car parks.
- **Steering-wheel and panel skip keys** go to the phone in AA Audio mode
  (next/previous track). The hooks are installed at Connect, after their
  addresses are checked, and they are removed on exit.
- **BT Audio is now the default.** Music plays over Bluetooth A2DP, so the CIC
  keeps its own source handling, volume range and skip keys. Navigation
  prompts still come over USB. The new **Switch Audio** button turns AA Audio
  (music over USB to the DSP) on or off.
- **Disconnect button.** Closes Android Auto on the phone properly
  (ByeByeRequest). You can press Connect again without unplugging the cable.
- **Screen modes.** The **Zoom Mode** button cycles through Normal, Fullscreen
  and Stretched. The mode is kept across restarts.
- **Settings files** `video.txt` (margins, with limits) and `driver.txt`
  (driver side; the default is left-hand drive).

### Picture and latency

- AA now uses a 720x360 area (the widest the DM642 DVD decoder outputs), with
  fixed built-in geometry. `geom.txt` is no longer used.
- Geometry hold: if the DVD service resets the picture to its PAL window, the
  plugin corrects it again. The picture fades in, so a wrong-sized frame no
  longer flashes on screen.
- Lower input delay: the default video lead is now 50 ms (was 300 ms). The
  start-up backlog is dropped once, and a watchdog resyncs when the display
  delay stays above 350 ms. The result is about 190 ms of delay, and long
  drives no longer freeze.
- Video frames are kept away from the 1 MiB wrap of the DSP ring buffer by
  adding filler NALs. This fixes the freezes, flicker and DSP errors every
  1 to 2 minutes.
- A new DSP firmware patch (late-frame skip counter) stops the DSP from
  dropping frames after a late frame. Before, the map froze after fast
  scrolling. The installer applies it automatically.
- After a DSP error, a new DSP session starts. Before, the picture stayed
  frozen.
- The AA picture comes back by itself after MENU, OPTION or reverse gear/PDC.
  Keyframe requests are answered within 100 ms.

### Other changes

- The night sensor is no longer sent. The phone uses its own day/night
  setting.
- The plugin waits 30 s for the phone (was 120 s), so a forgotten Connect no
  longer connects by surprise later.
- Installer: if `keymap.txt` or `vlead_ms.txt` is missing on the stick, the
  copy on the CIC is removed and the default applies. Old `geom*.txt` files
  are deleted.
- All status and log texts are now in English. The page was simplified, and
  the Logs button is now called Logging.
- Docs: new `docs/HALLAZGOS.md` with contributor findings (GPS, skip keys,
  DSP, HmiMain profiles).
