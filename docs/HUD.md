# Android Auto Turn-by-Turn Guidance on Factory HUD

Opt-in support for showing Android Auto turn-by-turn navigation guidance (maneuver arrow, distance, roundabout exit number) on BMW CIC factory Head-Up Displays via MOST FBlock `0x82` (`HUD_Terminal`).

## Architecture

1. **Android Auto channel (`src/libcicaa/aa_nav.h`, `src/libcicaa/aa_hud.h`)**:
   - Disabled by default (`hud.txt` / `nav.txt` absent or `off` -> Service Discovery is byte-identical to stock).
   - When enabled, declares `NavigationStatusService` (`CH_NAV = 8`, `ENUM` mode, 500 ms) in Service Discovery and parses `0x8003` (`NavigationStatus`), `0x8004` (`NavigationNextTurnEvent`), and `0x8005` (`NavigationNextTurnDistanceEvent`).
   - Pairs each turn event with its subsequent distance event (so a new arrow never flashes the previous turn's distance), clears on route stop / reroute / disconnect / 10 s staleness, and exposes the latest frame via `cicaa_hud()`.
2. **HUD protocol encoder & profiles (`src/plugin/hud_send.h`)**:
   - Encodes convex polygon arrows on the 126x126 `HUD_Terminal` canvas (`0x204` SetVisibility, `0x20E` SwitchVisibility, `0x210` TextareaSetText UTF-16BE, `0x21B` FillColor, `0x21D` ImageAddPolygon, `0x220` ImageRemoveAllItems) using 12-byte MTP gateway headers (subtype 1).
   - Uses double-buffered alternating arrow areas (`a`/`b`), leaving `b` empty at rest so BMW's native route guidance takes over cleanly.
   - Build-specific `HmiMain` addresses and ABI flags live in `kHudProfiles[]` and are verified by 15 FNV-1a code fingerprints before any call.

## Configuration (`/mnt/hbdebug/aap/hud.txt`)

| Content | Behavior |
|---|---|
| absent or `off` | Disabled (default) |
| `on` | Dry-run: declares AA channel 8 and logs decoded maneuvers to `cicaa.log` |
| `test look` | Read-only probe: logs HUD device/areas/guidance state, draws nothing |
| `test send` | Sends one static test arrow + `"123 m"` (only when BMW guidance is off) |
| `on send` | Live AA guidance on HUD while AA is in the foreground |
| `on send bg` | Live AA guidance on HUD even when AA is in the background |

## Build Support Status

- **AA Navigation Status & dry-run logging**: Works on all CIC builds.
- **`HmiMain` MOST sender**:
  - `B1107-501-1123S` (F30 CIC_L6_1107 Build 46): 15/15 fingerprints + vtable slots + `1107` ABI verified on-car; defaults to F30 L6 areas `{1,2,3,5,6}` (`4` is `Unit`), arrow box `{63,16,16}`, and `wait_ack=0` (MTP gateway routes `subtype 1` replies to `CicHighEceUsaSecond`).
  - `B1003-500-0947B` (E61 CIC 4.6.11 Build 51): Profile table populated with areas `{1,2,3,4,5}`, box `{63,63,31}`, and `wait_ack=1` (proven on-car in Issue #168).
  - Optional `areas=F,R,D,A,B` and `box=CX,CY,R` in `hud.txt` override the profile's default HUD area IDs and arrow center/radius if a car's `HUD_Terminal` layout differs.

## Credits

- `seriyodessit/bmw-cic-androidauto` (Issue #168, PolyForm Noncommercial 1.0.0) for the E61 `HUD_Terminal` sender and real-car Google Maps / Waze protocol findings.
- `josemalm32/bmw-cic-androidauto` (`research/hud-nav-guidance`) for the `CicHighEceUsaSecond` `HUD_Terminal` FktID reverse engineering.
- Protocol documentation from `Pedro98XX/bmw-cic-hud-carplay`, `m-zeb` (`bmw-cic-mmi` PR 36), and `JayJay3071/nbt-android-auto` (protocol descriptions only; no GPL code copied).
