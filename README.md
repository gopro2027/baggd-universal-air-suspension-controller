# baggd: universal air suspension controller

Open-source controllers for air suspension manifolds. They currently work with **Air Lift
Performance 3P / 3H** manifolds over Bluetooth Low Energy.

> **Unofficial.** baggd is not affiliated with, endorsed by, or sponsored by Air Lift Company. Air
> Lift, Air Lift Performance, 3P and 3H are trademarks of their owner and are used here only to
> say what baggd is compatible with.
>
> **Mostly untested on real hardware.** So far, on a bench 3P manifold (not in a car), the
> firmware connects, is authorised once the manifold is in pairing mode, takes control, and
> drives the valves manually. Everything else is untested. Keep the vehicle parked and stay near
> it when testing.

## What's here

| Folder | What |
|---|---|
| [`firmware/`](firmware) | ESP32 firmware (PlatformIO). Handheld touch controller for the Waveshare ESP32-S3-Touch-LCD-2.8 and the headless **baggd Stick** (ESP32 DevKit), both with game-controller support. |
| [`packages/baggd-ble/`](packages/baggd-ble) | Dependency-free TypeScript BLE client for Web Bluetooth and React Native. |
| [`web/`](web) | Next.js web controller using Web Bluetooth, deployed to GitHub Pages at [app.baggd.co](https://app.baggd.co). |

## Quick start

**Web controller:** open [app.baggd.co](https://app.baggd.co) in Chrome or Edge, or run it locally:

```bash
cd web
npm install
npm run dev   # http://localhost:3000
```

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
pio run -e controller_devkit -t upload  # baggd Stick
pio test -e native                      # host unit tests
```

See [`firmware/README.md`](firmware/README.md) and
[`firmware/docs/baggd-stick.md`](firmware/docs/baggd-stick.md) for details.

## License

GPL-3.0, see [LICENSE](LICENSE). `packages/baggd-ble` is MIT licensed so it can be reused in
other apps.
