# Credits

AAPlugin is written and maintained by [@josemalm32](https://github.com/josemalm32) (jmalm).
It would not work the way it does without the people below. Thank you!

## Main contributors

| Who | What |
|---|---|
| **[@wdijahah](https://github.com/wdijahah)** (scrypt_tokens) and the [bmw-cic-mmi](https://github.com/wdijahah/bmw-cic-mmi) CarPlay port | **DSP video**: the c64avc H.264 decoder for the DM642 and the L1 display route. Also the camera guard, iDrive and scroll-wheel keys, USB recovery, HmiMain profiles, DSP images and many ideas reimplemented here |
| **[@Wozzify](https://github.com/Wozzify)** | **Coding over USB**: [EWESB Coder](https://github.com/Wozzify/EWESB-Coder-Cic), a separate tool that codes the CIC (E-series) from a USB stick, including the `REMOTE_HMI` option the plugin menu needs |

## Code, profiles and translations

| Who | What |
|---|---|
| [@dertechnikfrea](https://github.com/dertechnikfrea) | Base of the microphone, AA voice, voice button and autoconnect; C16A profile (E9x LCI); `hmi_profile.py` for other CIC software versions; voice and microphone docs |
| pvalerio (SpoolStreet forum, Z4 E89) | Phone GPS from the CIC position, skip keys, Disconnect button, audio switch, focus recovery, first screen modes, DSP late-frame and low-delay fixes |
| [@cars-done](https://github.com/cars-done) | E60 LCI support through HmiMain build profiles, left-hand-drive fix, full-screen settings |
| [@patrus28](https://github.com/patrus28) | F10 profile (B1107-501-1123B) |
| [@K2xan](https://github.com/K2xan) | F10 profile (B1107-501-1123Q) |
| [@0lfu](https://github.com/0lfu) | Ideas for the menu in the CIC language, dropping the stale microphone backlog and compiler warnings |
| [@DutchE91](https://github.com/DutchE91) | Dutch and Polish texts |
| [@frvnzz](https://github.com/frvnzz) | French (fr-CA) and Spanish (es-US) texts, c64avc fixes and host check on macOS |
| [@ChadS24](https://github.com/ChadS24) | Out-of-bounds fix for short ADTS audio units |
| [@Skluks](https://github.com/Skluks) | DSP reboot when it never answers Start |
| [@antoniovazquezblanco](https://github.com/antoniovazquezblanco) | Finding the USB stick under `/mnt/umass*` |

## Analysis, logs and car tests

| Who | What |
|---|---|
| [@nParMaTuK](https://github.com/nParMaTuK) | Found and analysed the DSP image / `dspload` problem that left E90 C1A cars without video (#32); reverse gear reports (#31) |
| [@Jgocosta-spec](https://github.com/Jgocosta-spec) | Navigation voice and reverse gear diagnostics on E91 LCI (#31) |
| [@Alcatraz3](https://github.com/Alcatraz3) | Navigation voice report (#31), F30 testing (#26) |
| [@hdxbrain](https://github.com/hdxbrain), [@Pandza](https://github.com/Pandza) | DSP image 2026684 on E60 (#42) |
| [@przymul](https://github.com/przymul), [@Mikidutza149](https://github.com/Mikidutza149) | B0909 Build 84 (#67, #130) |
| [@gerton890-dotcom](https://github.com/gerton890-dotcom) | F30 testing (#45) |
| [@VicenteJankowski](https://github.com/VicenteJankowski) | F10 disconnections and failed reconnection (#125) |
| [@M-1964](https://github.com/M-1964), [@stefano0712a](https://github.com/stefano0712a) | Return from the reverse camera (#87, #123) |

Early reports: [@Zoli81](https://github.com/Zoli81), [@BeastyMinge](https://github.com/BeastyMinge),
[@panosmir](https://github.com/panosmir), [@Qnos299](https://github.com/Qnos299),
[@browserbackup6-cloud](https://github.com/browserbackup6-cloud),
[@bobcho9091-create](https://github.com/bobcho9091-create), [@Chairm0m0](https://github.com/Chairm0m0).

And everyone else who opened an issue, sent logs or tried a build in their car.

## Third-party software

* [mbed TLS](https://github.com/Mbed-TLS/mbedtls), Apache-2.0. See [NOTICE.md](NOTICE.md).
* c64avc, GPL-3.0. See [src/c64avc/LICENSE](src/c64avc/LICENSE).

Someone missing? Open an issue or a pull request.
