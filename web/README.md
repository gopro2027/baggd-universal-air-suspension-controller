# baggd (web)

A Next.js app for controlling an Air Lift Performance 3P/3H manifold from Chrome using Web
Bluetooth. It's built on [`../packages/baggd-ble`](../packages/baggd-ble), and is published to
GitHub Pages at https://app.baggd.co by `.github/workflows/pages.yml`.

```bash
npm install
npm run dev        # http://localhost:3000 in Chrome or Edge
```

- **Connect via Bluetooth** opens Chrome's device chooser. The list is filtered to the manifold's
  service UUID. Close any other controller app first, since the manifold talks to one controller at a time.
- **Try the simulator** runs a fake manifold in the page that uses the same wire protocol, so you
  can try the UI without hardware.

## Features

- Live pressure and height for each corner, with the ECU's target marked on the bar. Also shows
  tank pressure, outputs, ECU mode, faults, firmware versions and serial.
- Press-and-hold raise/lower per corner, plus front, rear and all. The valves close when you let
  go, when the pointer is cancelled or loses capture, and when the window blurs or the tab is
  hidden. You can't raise one corner while lowering another.
- The 5 presets: tap to recall. "Save current…" then tap a preset to overwrite it with the current
  heights or pressures.
- psi/bar toggle and a raw frame log (expand "Frame log"), handy for checking the protocol.
- The client ID (8 chars sent in the CONNECT message) is generated once and kept in localStorage.

## Using it from a phone

Web Bluetooth needs a secure context. `localhost` counts, but a LAN IP doesn't. To open the app
from Chrome on Android, run `npm run dev:https` (self-signed certificate) and browse to
`https://<your-pc-ip>:3000`, or deploy it anywhere with HTTPS. iOS Safari doesn't support Web
Bluetooth. Use the Bluefy browser there, or build a React Native app with the `react-native-ble-plx`
transport in `baggd-ble`.

> Unofficial, and not affiliated with Air Lift Company. Only the connection, authorisation and
> manual valve control have been confirmed on a real (bench) manifold, using the
> [`firmware`](../firmware); this web app itself hasn't been run against hardware. Stay near the
> vehicle and keep it parked when testing.
