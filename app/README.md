# baggd app

One codebase for the baggd app on iOS, Android and the web, built with
[Expo](https://expo.dev) (React Native), Expo Router and React Native Web. The web build is a
static site, deployed to GitHub Pages at [app.baggd.co](https://app.baggd.co) by
[`.github/workflows/pages.yml`](../.github/workflows/pages.yml).

It talks to the manifold through [`packages/baggd-ble`](../packages/baggd-ble), which it uses as
TypeScript source (`"baggd-ble": "file:../packages/baggd-ble"`; Metro watches that folder).

> **Unofficial and untested on real hardware.** The app works with Air Lift Performance 3P / 3H
> manifolds and manifolds built on the DOWN BLE module (sold under the Airtekk name, among
> others). It is not affiliated with or endorsed by Air Lift Company, Airtekk or the module's
> maker. It has been checked against the 3P and DOWN simulators only. Keep the vehicle parked and
> stay near it when testing.

## What it does

- **Connect.** Web: the browser's Bluetooth chooser (Chrome or Edge on desktop and Android;
  Safari and Firefox have no Web Bluetooth). iOS and Android: an in-app scan list, plus
  "Reconnect" to the last manifold. The brand (3P or DOWN) is detected from the advertisement and
  GATT services.
- **Simulators** for both brands, so you can try everything without a manifold.
- **Ride:** live pressure per corner (and height on 3P), a level bar with the target marker,
  press-and-hold up/down per corner and for front, rear and all. One corner can't be raised while
  another is lowered, and valves close when you let go, when the app goes to the background, or
  when the page loses focus.
- **Game controller:** a pad paired with the phone (or connected to the computer, on the web)
  drives the valves and recalls presets with the same layout as the baggd Buddy: left stick for
  the front and the left side, right stick for the rear and the right side, B + left stick for
  one-stick pads, L1 + R1 to arm or disarm, R2 + D-pad or R2 + Y for presets. Pad and touch
  requests are merged, so the direction already moving wins. A pad does nothing until it has been
  seen at rest (after connecting and after the app comes back), and leaving the app releases it.
- **Presets** (3P) / **gears** (DOWN): recall, and save the current ride to a slot. DOWN allows
  one gear change every 3 s.
- **Tank**, **status** (ECU mode, controller, motion and faults on 3P; active gear and PIN on
  DOWN), **device** info (3P serial, MAC suffix, firmware and API versions, client ID).
- **DOWN module:** lie down, gear on ignition, enabled gears, drop on ignition off, and set or
  clear the PIN. Nothing is written on connect and every write asks first. The settings bit
  polarity is unverified on a real module.
- **Frame log** with a filter, both directions.
- psi or bar, and the 3P client ID, are remembered between visits (same `localStorage` keys as
  the old web controller, so web users keep theirs).

## Develop

```bash
npm install
npm run web          # web dev server, http://localhost:8081
npm run typecheck
npm run build:web    # static export to dist/
npm run doctor       # expo-doctor
```

`src/app` holds the Expo Router routes, `src/components` the screens, `src/hooks/useSuspension.ts`
the connection state, and `src/ble` the platform glue: `connect.web.ts` (Web Bluetooth) and
`connect.ts` (react-native-ble-manager on iOS and Android). `src/hooks/useManualControl.ts` merges
touch and controller requests through baggd-ble's `ManualArbiter`. Controller input comes from
`src/gamepad/padInput.web.ts` (the browser Gamepad API) or `src/gamepad/padInput.ts`, backed by the
local native module in [`modules/baggd-gamepad`](modules/baggd-gamepad) (GameController on iOS, a
window input hook on Android). `HoldButton.web.tsx` is a real
`<button>` with pointer capture; `HoldButton.tsx` uses react-native-gesture-handler so two buttons
can be held at once.

## Phones

Bluetooth uses `react-native-ble-manager` and controllers use the local `baggd-gamepad` module,
both native code, so the app needs a
[development build](https://docs.expo.dev/develop/development-builds/introduction/) rather than
Expo Go. [`eas.json`](eas.json) has a `development` profile (dev client, internal distribution,
Android APK) and a `preview` profile.

**Android**

```bash
npx eas-cli build -p android --profile development   # cloud build, installable APK
# or, with Android Studio and a phone connected over USB:
npm run android
```

Then run `npm start` and open the project from the dev build. Android 12+ asks for the Nearby
devices permission; Android 11 and older ask for location (needed for BLE scans there).

**iOS** needs an Apple Developer account to install a build on an iPhone, even for testing:

```bash
npx eas-cli build -p ios --profile development
```

The Bluetooth permission text comes from the `react-native-ble-manager` plugin settings in
[`app.json`](app.json).

## What's not done yet

- App Store and Play Store listings (icons, privacy policy, EAS Submit).
- 3P extras the firmware has but the app doesn't: compressor control, display settings,
  calibration.
- Reconnecting automatically when the link drops.
