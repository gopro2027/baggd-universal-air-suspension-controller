# Supported modules

The app speaks two manifold protocols: **Air Lift Performance 3P/3H** and the
**DOWN** controller. The DOWN board (made by Shenzhen DEPCON) is resold under
several brands. Each brand ships its own rebranded phone app, but the Bluetooth
protocol is the same, so they all work here.

## DOWN controller — one protocol, many brands

Publisher of the rebranded apps: "Auto jaw co ltd" (AUTO JAW CO., LTD). Board
family seen in the wild: DN-PC1148, DN-PC3178, DN-VP.

| Brand | Phone app(s) | Status |
|---|---|---|
| Airtekk (Airtekk Engineering) | Airtekk, Airtekk S2+ | Tested on a real car (Stage 2+) |
| Maxload AIRRIDE | AirP1, Maxload P1 | Protocol match, not yet hardware-tested |
| The Lab Built Air | LabAir | Protocol match, not yet hardware-tested |
| ONAIR | ONAIR Remote | Reported — app layout and feature set match DOWN (pressure-only, 5 presets, rise-on-start); not yet confirmed by UUID or hardware |
| DOWN (OEM / unbranded) | DOWN | Base app the others are built on |

All of these use the same app shell with identical control (four struts up /
down / side-to-side, plus tank and strut pressure). Only Airtekk is confirmed on
hardware. To confirm a new brand, check that its BLE **service UUID** matches the
DOWN service in `packages/baggd-ble/src/down/protocol.ts`.

## Air Lift

- **3P / 3H** — supported via the 3P protocol.

## Known, but NOT DOWN (don't add without checking)

- **MAXLOAD HP2 / P2** — newer Maxload system with height sensors; likely a
  different protocol. Untested.
- **Airlux** (publisher Octoco) — a separate air-suspension controller, not DOWN.
- Exhaust-valve and boost apps from the same publisher (X-FLAP, SWICA, SHADOW
  E-Valve, Evox Valvetronic, Tneer, iBoost2) — different hardware, not air
  suspension.
