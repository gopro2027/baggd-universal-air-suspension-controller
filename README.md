# baggd: universal air suspension controller

Open-source controllers for air suspension manifolds over Bluetooth Low Energy. They work with
**Air Lift Performance 3P / 3H** manifolds and with manifolds built on the **DOWN** BLE module
(sold under the Airtekk name, among others).

> **Unofficial.** baggd is not affiliated with, endorsed by, or sponsored by Air Lift Company,
> Airtekk or the DOWN module's maker. Air Lift, Air Lift Performance, 3P, 3H and Airtekk are
> trademarks of their owners and are used here only to say what baggd is compatible with.
>
> **Mostly untested on real hardware.** So far, on a bench 3P manifold (not in a car), the
> firmware connects, is authorised once the manifold is in pairing mode, takes control, and
> drives the valves manually. Everything else is untested, including the app against a real
> manifold and anything DOWN, which has only been run against the simulator. Keep the vehicle
> parked and stay near it when testing.

## What's here

| Folder | What |
|---|---|
| [`firmware/`](firmware) | ESP32 firmware (PlatformIO). Handheld touch controller for the Waveshare ESP32-S3-Touch-LCD-2.8 and the headless **baggd Buddy** (ESP32 DevKit), both with game-controller support. |
| [`app/`](app) | The baggd app for iOS, Android and the web (Expo / React Native). The web build is deployed to GitHub Pages at [app.baggd.co](https://app.baggd.co). |
| [`packages/baggd-ble/`](packages/baggd-ble) | Dependency-free TypeScript BLE client (3P and DOWN) for Web Bluetooth and React Native. |

See [`SUPPORTED_MODULES.md`](SUPPORTED_MODULES.md) for the air-suspension systems this app works with, including the brands that resell the DOWN controller (Airtekk, Maxload/AirP1, LabAir).

### Dances, phone presets and the tab layout (DOWN and 3P/3H)

Ported from the AirPlayground app by [@accord](https://instagram.com/accord):

- **Dance tab:** Wave, Sway, Nod, Twist, Flip-Flop, Maybach, Hop and Maybach Classic, plus a recorder that replays your own moves. Repeat count, move length and pause are adjustable.
- **Presets tab:** extra presets kept on the phone, next to the module's own gears (which are unchanged). Applying one pulses the two corners furthest from target until every corner is within the chosen accuracy.
- **Safety:** nothing runs until you enter a max corner PSI (there is no default). Runs stop on that max, an optional min tank, optional axle minimums, stale data, a dropped link or leaving the app. No single move stays open over 4 s, and touch buttons and controllers are paused while a run is going. Moves go through `moveMixed()`: on DOWN the same jog frames as the touch buttons, on 3P/3H the same manual valve frames held at full speed. A 3P/3H opens corners one direction at a time, so dance steps that raise one side while lowering the other (Sway, Nod) run as two halves, down then up, and presets move corners going the same way together. Nothing writes the preset slots, settings or PIN. 3P/3H runs have only been tested against the simulator so far.
- **Layout:** five tabs (Car, Dance, Presets, Controller, Settings) with an accent colour picker. Every existing panel is still there, and the classic one-page dashboard is under Settings → Layout.

The logic is in `app/src/lib/automation.ts` (no React imports). The UI is in `app/src/components/{TabbedDashboard,DancePanel,PhonePresetsPanel,ap}.tsx`.

## Quick start

**App on the web:** open [app.baggd.co](https://app.baggd.co) in Chrome or Edge (desktop or
Android), or run it locally:

```bash
cd app
npm install
npm run web   # http://localhost:8081
```

**App on a phone:** see [`app/README.md`](app/README.md). Bluetooth needs a development build
(not Expo Go).

**BLE client tests:**

```bash
cd packages/baggd-ble
npm install
npm test
```

**Firmware:**

```bash
cd firmware
pio run -e controller_ws2p8 -t upload   # 2.8" touch controller
pio run -e controller_devkit -t upload  # baggd Buddy
pio test -e native                      # host unit tests
```

See [`firmware/README.md`](firmware/README.md) and
[`firmware/docs/baggd-buddy.md`](firmware/docs/baggd-buddy.md) for details.

## License

GPL-3.0, see [LICENSE](LICENSE). `packages/baggd-ble` is MIT licensed so it can be reused in
other apps.
