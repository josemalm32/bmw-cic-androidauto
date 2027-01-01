# Building

The plugin is built for the BMW CIC HIGH: a SuperH core, QNX Neutrino 6.3.2.
The build is one Python script and two toolchains.

## 1. What you need

| # | What | Licence | Where |
|---|------|---------|--------|
| 1 | **QNX Momentics 6.3.x with the SH4 target** | Paid, per seat | [my.qnx.com][qnx63] → Download → "QNX Momentics 6.3.x [EOL]" |
| 2 | **TI C6000 code generation tools 7.4.24** | Free, but registration | [ti.com][ticgt] → C6000-CGT 7.4.24 |
| 3 | **Python 3.8 or later** | Free | The system package manager |
| 4 | **The AA head-unit certificate** | From the maintainer | `certs/AAHU.CRT` and `certs/AAHU.KEY` |

Everything else comes with the repository: mbed TLS and lwIP as submodules, the
firmware of the Wi-Fi dongle in `fw/`, and the sources of the DSP decoder.

[qnx63]: https://myqnx.com/download/group.html?programid=9557
[ticgt]: https://www.ti.com/tool/download/C6000-CGT/7.4.24

## 2. The QNX toolchain

The build needs two things from Momentics.

**The host tools with the SH cross-compiler.** The build calls these by name:

```
ntosh-gcc-3.3.5   ntosh-g++-3.3.5   ntosh-as   ntosh-ld   ntosh-strip
```

They live in `$QNX_HOST/usr/bin`. Momentics 6.3.2 is from 2007; the compiler is
gcc 3.3.5, which has no variable-length arrays. The sources of this project do
not use them.

**The SH4 target.** The compiler links against the C library of the target:

```
$QNX_TARGET/shle/lib/libc.so.2
$QNX_TARGET/usr/include/
```

`shle` is SuperH little-endian. The package for the x86 target (`nto632`) does
not have it.

### The headers of the target

The target must carry the USB client API and the ALSA layer:

```
$QNX_TARGET/usr/include/sys/usbdi.h
$QNX_TARGET/usr/include/sys/asoundlib.h
$QNX_TARGET/usr/include/sys/asound.h
$QNX_TARGET/usr/include/sys/asound_common.h
```

They are in the QNX Neutrino Core OS and Development Environment for SuperH,
which the installation puts in the target. A target that does not have them
cannot build the plugin, the session or the wireless helper.

### The host tools are 32-bit

The Momentics 6.3.2 host tools are 32-bit binaries from 2007. On a 64-bit
Linux of today they need the 32-bit runtime:

```bash
# Arch, Manjaro
sudo pacman -S lib32-glibc gcc-lib32
```

glibc is backward compatible, so the tools normally run unchanged. On Debian and
Ubuntu: `sudo apt install libc6-i386 lib32stdc++6`.

On Windows the host tools are native 32-bit programs and need nothing extra. The
build then wants Git for Windows, because the DSP build is a shell script:
`git_bash()` in `tools/build.py` finds it.

## 3. The TI toolchain

The H.264 decoder for the DM642 DSP is built with the TI C6000 compiler. The
Linux installer is `ti_cgt_c6000_7.4.24_linux_installer_x86.bin` (37 MB); the
Windows one is `ti_cgt_c6000_7.4.24_windows_installer.exe`. There is no licence
key and no fee, but the download needs a TI account and an export-control
registration.

The build expects the compiler in `$C6X_ROOT`:

```
$C6X_ROOT/bin/cl6x
```

The helpers library `rts_helpers.lib` is found inside the installation by
`src/c64avc/scripts/dsp_build.sh`. Set `RTS_HELPERS` to point at it yourself if
the script does not find it.

## 4. The certificate

Android Auto does not run without a head-unit certificate. The build takes it
from `certs/` and puts it on the stick as `AAHU.CRT` and `AAHU.KEY`:

```
certs/AAHU.CRT      the certificate, PEM
certs/AAHU.KEY      the key, PEM
```

The build works without it, but the installer warns and the phone will not
connect. The certificate is private and is not in the repository.

## 5. The sources that come with the repository

```bash
git clone --recursive https://github.com/josemalm32/bmw-cic-androidauto.git
# or, in an existing clone:
git submodule update --init --recursive
```

| What | Where | Licence |
|------|-------|---------|
| mbed TLS 3.6.7 | `third_party/mbedtls` | Apache-2.0 |
| lwIP 2.2.1 | `third_party/lwip` | BSD-3 |
| The firmware of the dongle | `fw/` | Realtek |
| The H.264 decoder for the DSP | `src/c64avc` | see `NOTICE` |

## 6. The build

```bash
export QNX_HOST=/path/to/QNX630/host/linux/x86
export QNX_TARGET=/path/to/QNX630/target/qnx6
export C6X_ROOT=/path/to/c6000_7.4.24

python3 tools/build.py --out out
```

The defaults are the Windows paths of an installation in `C:\QNX630`.

| Variable | Default | What it is |
|----------|---------|------------|
| `QNX_HOST` | `C:/QNX630/host/win32/x86` | The host tools |
| `QNX_TARGET` | `C:/QNX630/target/qnx6` | The target libraries and headers |
| `C6X_ROOT` | `~/Downloads/c6000_7.4.24` | The TI compiler |
| `MBEDTLS_DIR` | `third_party/mbedtls` | The mbed TLS sources |

### What comes out

```
out/usb/                      the content of the stick
out/AAPlugin-1.2.0-dev.zip    the same, zipped
out/AAPlugin-SD-1.2.0-dev.zip the same, for the 800x480 variant (--sd)
out/AAPlugin-Uninstaller-1.2.0-dev.zip the stick that takes the plugin off
```

The stick is FAT32, and everything goes to its **root**, not into a folder:

```
copie_scr.sh      the installer, encoded so that the CIC runs it
AAP/              the payload
AAHU.CRT          the certificate        (only with certs/)
AAHU.KEY          the key                 (only with certs/)
```

The payload holds the plugin for the flash, the library and the helpers for the
drive, the DSP blobs, and the wireless helper with the firmware of the dongle:

```
AAP/libcicaa.so          the AA protocol, the session and the transport
AAP/libaahmi.so          the plugin
AAP/AAPlugin.so          the shim that the flash loads
AAP/cicaalive            the feeder of the DSP
AAP/aadsp                the AA audio for the music DSP
AAP/aapsplash            the installer screen
AAP/aawireless           the wireless helper: the dongle, the access point, Bluetooth
AAP/fw/*.bin             the firmware of the dongle (Realtek)
AAP/cpldsp/              the H.264 decoder of the DSP
AAP/texts.bin            the translations
```

The uninstaller is a separate script. It takes no arguments and writes to `out/`:

```bash
python3 tools/build_uninstaller.py
```

## 7. Working on the code without the toolchain

The build for the car needs the licensed toolchain. Most of the work does not.

```bash
python3 tools/test_aa_wpp.py         # and the other tests
```

The tests in `tools/` cover the protocol, the Bluetooth service record, the link
between the helper and the session, and the parsers that read what the phone
sends. The full list of them is the `test_*.py` files in `tools/`. They run on a
desktop with Python 3.8+ and gcc.

The sources of the wireless stack also build with the host compiler and the
strict warnings, so a mistake shows up without a car.

## 8. When the build stops

| Message | What it means |
|---------|---------------|
| `QNX SH toolchain not found in ... (set QNX_HOST)` | `$QNX_HOST/usr/bin` has no `ntosh-gcc-3.3.5`. The path is wrong, or the installation is the x86 one |
| `TI C6000 code generation tools not found in ... (set C6X_ROOT)` | No `bin/cl6x` under `$C6X_ROOT` |
| `mbed TLS 3.6.7 not found at ... (set MBEDTLS_DIR)` | The submodule is not checked out |
| `third_party/lwip: missing ...` | The same, for lwIP |
| `mbed TLS patch does not apply: wrong mbed TLS version? (need v3.6.7)` | The mbed TLS in `third_party/mbedtls` is not the version the patches expect |
| `stdio.h: No such file or directory` | `$QNX_TARGET/usr/include` is missing. The installation needs the target, not only the host tools |
| `sys/usbdi.h: No such file or directory` | The target has no USB client API. The target of the installation is needed, not only the host tools |
| `c64avc DSP blob build failed` | The TI compiler ran and did not like the sources. The log of the compiler is in `out/build/c64avc/` |

The build stops on the first error and keeps what it has in `out/build/`, so the
next run is quicker.

## 9. What the installer does with it

The stick is read by the CIC itself: plug it in after the car has started, and
the CIC runs `copie_scr.sh`. The installer checks the HmiMain build and the DSP
image of the car, and refuses to touch anything it does not know.

It puts the plugin on the flash and the payload on the drive:

```
/mnt/EFS_RO/Hmi/data/ro/Plugins/AAP/    AAPlugin.so, AAPlugin.xml, AAPlugin.manifest
/mnt/hbdebug/aap/                       libcicaa.so, libaahmi.so, cicaalive, dspload,
                                        aadsp, aawireless, fw/, texts.bin, hu.crt, hu.key
```

The settings on the stick root are installed next to them, and are read at every
start. The name is the same with `.txt` or `.TXT`: `keymap.txt`, `vlead_ms.txt`,
`video.txt`, `driver.txt`, `gps.txt`, `dra300_ms.txt`, `dra300_packs.txt`,
`maxfps.txt`. A setting that is on the stick is installed; a setting that is not
on the stick is removed from the car, so that the built-in default applies. A
stick pulled out early takes nothing off the car.

The wireless helper needs the dongle in the **glovebox** USB port. It is
started by the Wi-Fi button on the plugin page and it holds the dongle until the
plugin goes.
