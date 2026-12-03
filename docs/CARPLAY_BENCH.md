# CarPlay USB bench build

The receiver is a separate executable. The regular Android Auto build and USB installer do not start or install it.

- Initialize the pinned Mbed TLS submodule. Put lwIP 2.2.1 (`77dcd25a72509eb83f72b033d219b1d40cd8eb95`) and Monocypher 4.0.2 (`0d85f98c9d9b0227e42cf795cb527dff372b40a4`) under one directory as `lwip` and `monocypher`.
- Run `python tools/build.py --carplay-deps <directory>` to build `out/build/cic_carplay`. Run the regular build for the updated AAPlugin and `cicaalive`.
- On a bench CIC with Android Auto idle, install the updated AAPlugin and `cicaalive` using the regular procedure, then place `cic_carplay` under `/mnt/hbdebug/aap`. Run `sh carplay-bench.sh /path/to/accessory.p7b`, then select Connect on the AAPlugin page. Unplug the iPhone or terminate the launcher to stop the bench session. If the USB interface is busy, stop iPod playback and retry with the phone unplugged until the receiver starts waiting for it.
- The public PKCS#7 file must match the certificate read from the authentication chip. On CIC the stock iPod stack starts `io-fs-media` with `acp=i2c:path=/dev/i2c0` for 05ac:12ff (`etc/config/umass-enum-en5-in-car.cfg`, also in `vdev-medialaunch`), so the default node is the QNX I2C master `/dev/i2c0`, driven with `DCMD_I2C_SEND` and `DCMD_I2C_SENDRECV`. The receiver uses slave address 0x10 (the stock `iofs-i2c-ipod.so` default) and falls back to 0x11. Reads use `DCMD_I2C_SENDRECV`, as the stock driver does. `CIC_CARPLAY_ACP_ADDR` forces an address. `CIC_CARPLAY_ACP_NODE` selects another node, and `/dev/i2c/i2c_0/acp` (NBT) uses plain read/write. The chip has not been read on a car yet. The bench build targets 30 fps, video and iDrive.

## Authentication chip check

With the iPhone unplugged (so `io-fs-media` is not using the chip), run `/mnt/hbdebug/aap/cic_carplay --probe-acp /fs/ram3/acp-cert.der`. Expect `acp: /dev/i2c0 answers at address 0x10`, `version 0x03 (2.0B)` or `0x05 (2.0C)`, and `acp probe: ok`. The saved certificate is what the public PKCS#7 file must match.

On CIC units without `/dev/urandom`, set `CIC_CARPLAY_ENTROPY_FILE` to a private file of fresh cryptographically random bytes supplied from a trusted host (at least 64 bytes). Generate a fresh file for each launch.

The NBT upstream revision and licensing are recorded in [src/carplay/UPSTREAM.txt](../src/carplay/UPSTREAM.txt).

Run `bash tools/carplay-host-check.sh <directory>` on Linux with GCC and Python 3 for NCM, the CIC video ring and simulated AirPlay authentication checks.

## USB diagnosis before MFi

With Android Auto and iPod playback idle, run `/mnt/hbdebug/aap/cic_carplay --probe-usb` on the bench CIC and plug in the iPhone. Expect `usb probe: multiplexor and NCM endpoints opened`. The probe releases USB and exits before lockdown or CarPlay session negotiation, so a certificate is unnecessary for this check. The entropy setting above still applies. Unplug the phone before starting the full test.

## MFi identity from files (no chip)

The CIC has no reachable authentication chip, so the receiver can sign in software. Put the accessory certificate `MFI.P7B` (PKCS#7, DER or PEM) and its private key `MFI.PK8` (unencrypted PKCS#8, DER or PEM) on the root of the stick; the installer copies them to `/mnt/hbdebug/aap/carplay/mfi.p7b` and `mfi.pk8` (mode 600). With both present `cic_carplay` uses them by default; `--mfi-cert P7B --mfi-key PK8` selects others, and `--mfi-cert` alone keeps the old check against the chip. An RSA key behaves as an ACP 2.0 (PKCS#1 v1.5 over SHA-1), an EC P-256 key as an ACP 3.0 (ECDSA SHA-256, raw r|s). `--probe-acp` also uses the installed files and signs a test digest.
