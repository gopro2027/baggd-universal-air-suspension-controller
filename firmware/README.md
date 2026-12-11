# baggd controller (Waveshare ESP32-S3-Touch-LCD-2.8)

A handheld wireless controller for **Air Lift Performance 3P / 3H** manifolds, and (as a separate
build, see [Flavors](#flavors-3p-and-down)) for manifolds built on the **DOWN** BLE module, such as
Airtekk. It is modelled on
the [OAS-Man Wireless_Controller](https://github.com/gopro2027/ArduinoAirSuspensionController/tree/main/Wireless_Controller),
but talks to the Air Lift manifold over BLE. The protocol code lives in `lib/mlink` (C++) and
[`../packages/baggd-ble`](../packages/baggd-ble) (TypeScript).

> **Unofficial and mostly untested on real hardware.** Not affiliated with or endorsed by Air Lift
> Company. Before you rely on it, test it with the vehicle parked, see "First run on the car"
> below.
>
> **Tested so far** (on a bench 3P manifold, not in a car): the
> controller connects, is authorised after the manifold is put in pairing mode, takes control,
> and **manual valve control works**. Everything else is untested: presets, height and pressure
> modes, calibration, settings, ride-height sensors, 3H systems, game controllers, and whether the
> manifold rejects an unknown client ID outside pairing mode.

| Home | Presets | Settings | Diagnostics |
|---|---|---|---|
| ![](docs/screenshots/home.png) | ![](docs/screenshots/presets.png) | ![](docs/screenshots/settings.png) | ![](docs/screenshots/diagnostics.png) |

| Compressor | Calibration questions | Manual calibration |
|---|---|---|
| ![](docs/screenshots/compressor.png) | ![](docs/screenshots/calibration_questions.png) | ![](docs/screenshots/calibration_manual.png) |

| Game controllers | Managing a controller |
|---|---|
| ![](docs/screenshots/gamepads.png) | ![](docs/screenshots/gamepads_manage.png) |

These screenshots come from the host UI preview (see below), which runs the real UI code against
the simulator.

## Features

Full manifold control over BLE, except manifold firmware updates:

- **Live data:**
  - corner pressures and heights, with the ECU's target marker
  - tank pressure and compressor running
  - height or pressure mode
  - faults, with a badge that opens Diagnostics
  - vehicle moving/accelerating
- **Manual control:**
  - press-and-hold raise/lower for each corner, plus Front, Rear and All
  - holding a button longer switches to fast up/down (FULL_UP/FULL_DOWN)
  - raise and lower can't be mixed
- **Presets:** recall presets 1–5, and save the current ride into one. They are shown as height %
  or pressure, whichever mode the manifold is in.
- **Manifold settings:**
  - **Operation:** rise on start, preset maintain, min driving height, height/pressure control
    mode, axle equalization (anti cross-load), show mode
  - **Manifold display:** units, all-up and all-down button functions
  - **Compressor:** manual force on/off, enable/disable, single/dual, max tank pressure, duty cycle
  - **Setup:** preset tap mode, min battery voltage, factory reset (double confirmation)
- **Calibration:**
  - status of every calibration flag
  - the full wizard: accelerometer, auto or manual pressure, pressure, auto or manual height
    limits, height
  - fault handling, Retry and Cancel
  - "calibration in progress — take control?" when you connect during a calibration
- **Diagnostics:**
  - ECU mode, sub-mode and controller
  - accelerometer, analog inputs and outputs
  - raw height-sensor A/D stream
  - firmware versions, serial number, and link counters
- **Controller:**
  - psi/bar, brightness, screen dimming
  - drive lock: refuses control while the manifold reports the vehicle moving
  - BOOT-button shortcuts, the same as OAS-Man: double-press-hold = all up, long press = pick a
    preset
  - client ID, forget/pair manifold
- **Game controllers** (Bluepad32, like OAS-Man): BLE gamepads connect to the controller, and the
  controller relays their input to the manifold. See [Game controllers](#game-controllers).
- **Safety:**
  - valves only open while a button is held
  - releasing, dimming, switching tabs, the power key, losing the link and drive lock all close them
  - leaving a calibration always returns the ECU to manual control

## Build and flash

Use [PlatformIO](https://platformio.org/). Always name the env.

| Env | What it is |
|---|---|
| `controller_ws2p8` | Real firmware: connects to the manifold over BLE |
| `controller_ws2p8_sim` | Same UI with a built-in simulated manifold, for trying it on the bench with no car |
| `controller_devkit` | Headless build for a plain ESP32 DevKit, see [ESP32 DevKit (headless)](#esp32-devkit-headless) |
| `controller_devkit_sim` | The DevKit build with the simulated manifold |
| `ws2p8_down`, `ws2p8_down_sim`, `devkit_down`, `devkit_down_sim` | The same four builds for DOWN manifolds |
| `native` | Host unit tests for `lib/mlink` and `lib/down` (protocol, session, calibration wizard, gamepad mapping) |
| `ui_preview`, `ui_preview_down` | Host program that renders the UI offscreen and writes screenshots |

```bash
pio run -e controller_ws2p8 -t upload
```

```bash
pio device monitor
```

```bash
pio test -e native
```

UI preview:

```bash
pio run -e ui_preview
```

```bash
.pio/build/ui_preview/program.exe preview
```

```bash
python tools/ui_preview/to_png.py preview
```

The firmware uses the same Bluepad32 framework as the OAS-Man manifold: `espressif32@6.10.0` with
[gopro2027/pio-framework-bluepad32](https://github.com/gopro2027/pio-framework-bluepad32)
(Arduino 2.0.17 / ESP-IDF 4.4, Bluepad32 4.1, BTstack), plus LVGL 9.6. BTstack is the only BLE host,
so the manifold link (`src/link/btstack_link.cpp`) and the gamepads share it. The first build
downloads the framework (about 200 MB) into `.pio/packages` (`packages_dir`), so it doesn't
replace the stock framework other projects use.

The `native` and `ui_preview` envs need a host GCC; on Windows that's MSYS2 UCRT64. They link
statically because MSYS2's libstdc++ import library crashes `ld` on some installs.

## Using it

1. **Power:**
   - Hold the power key to switch on.
   - Short press turns the screen off (this also closes the valves).
   - Hold for 2 s to shut down.
2. **Pairing:**
   - The controller scans for the Air Lift BLE service and pairs automatically if exactly one
     manifold is in range.
   - Otherwise pick one under **Settings → Manifold**.
   - The MAC is remembered; **Forget manifold** clears it.
3. **Authorisation:** on connect the controller sends an 8-character client ID.
   If the manifold answers "not authorised", the home screen says so. A new controller
   needs the manifold in pairing mode the first time it connects: put it in pairing mode with the
   ACC-wire procedure in Air Lift's 3P documentation (tested), then connect. You can view or
   change the ID under **Settings → Controller**; a new ID means pairing again.
   - The manifold's RN4020 BLE module takes one connection at a time, so close the official app
     first (expected from the module, not yet tested).
4. **Calibration:** if the manifold reports it is uncalibrated, you'll be offered the wizard after
   connecting. Preset recall and save are blocked until it's calibrated; manual
   control isn't.

### First run on the car

Park on level ground, close any phone app, and keep a hand on the ignition.

1. Run `pio device monitor` and watch for `Connecting to …`, `Connected`, and then no `rejected` /
   `did not answer` message.
2. Check the Home screen values match the wired display.
3. Briefly bump one corner up and down.
4. Only then try presets and settings.

If something looks wrong, **Settings → Diagnostics** shows frame and error counters, and the
serial log shows the link state.

### Game controllers

The controller acts as a relay: a [Bluepad32](https://github.com/ricardoquesada/bluepad32) gamepad
connects to the 2.8" controller, and the controller turns its sticks and buttons into the same
manual-control and preset commands the touch screen sends. The manifold only ever sees one client.

**Supported pads:** BLE only. The ESP32-S3 has no Classic Bluetooth, so PS3/PS4/PS5, Wii and Switch
Pro controllers, and 8BitDo pads, can't connect (they can on the
[ESP32 DevKit build](#esp32-devkit-headless)). These work (per the [Bluepad32 list](https://github.com/ricardoquesada/bluepad32/blob/main/docs/supported_gamepads.md)):
- Xbox Series X|S and Xbox One controllers with the BLE firmware
- Stadia and Steam controllers
- Nintendo Switch 2 Pro Controller and Switch 2 Joy-Con
- generic BLE HID gamepads

**Pairing:**
1. Go to **Settings → Game controllers** and tap **Pair new controller**. Pairing stays open for
   60 s; tap the button again to stop.
2. Put the pad in its BLE pairing mode.
3. The first pad that connects is added to the list, and pairing closes.

Only paired pads can connect; any other pad is refused. Up to 4 pads can be paired, and 3 can be
connected at once (the BLE radio also has to hold the manifold link and keep scanning).

**Mapping** (OAS-Man's, plus presets). Driver side = left (LF/LR), passenger side = right (RF/RR).

| Input | Action |
|---|---|
| Left stick left / right | driver side up / down |
| Left stick up / down | front up / down |
| Right stick right / left | passenger side up / down |
| Right stick up / down | rear up / down |
| Hold B | the left stick works the right stick's corners (single-stick pads) |
| L1 + R1 | arm / disarm the pad (starts armed; rumbles) |
| Hold R2 + D-pad down / left / up / right | presets 1 / 2 / 3 / 4 |
| Hold R2 + Y | preset 5 |
| Home / system button | disconnect the pad |

- Valves stay open only while a stick is held, the same as the touch buttons.
- Touch and pad holds combine. The 3P can only move one direction at a time, so whichever
  direction started first wins, and the opposite request waits until it's released.
- Drive lock, the calibration wizard, and turning **Gamepad control** off all block pad input.
- A pad that disconnects or disarms releases its corners at once.
- Presets run only when the manifold is calibrated and the vehicle isn't moving.

**Managing pads:** the **Game controllers** page lists every paired pad, with its name, MAC,
and connection state (battery and armed state when connected). The status bar shows how many are
connected. Tap a pad to:
- **Disconnect** it (connected pads only). It can reconnect later.
- **Remove** it. This deletes its bond, so it has to be paired again.

**Disconnect all** and **Forget all controllers** act on every pad at once.

## ESP32 DevKit (headless)

The same controller firmware, minus the screen, for a plain ESP32 DevKit (WROOM or WROVER, 4 MB
flash). It's meant to stay plugged into USB power in the car. This is the **baggd Stick**; its
customer-facing manual is [docs/baggd-stick.md](docs/baggd-stick.md).

- **Pads:** the classic ESP32 has Classic Bluetooth as well as BLE, so Bluepad32 also accepts
  classic pads (PS3/PS4/PS5, Switch Pro, Wii, 8BitDo) alongside the BLE ones listed above.
- **Mapping and safety rules:** the same as the 2.8" controller.
- **Buttons:** none are used.
- **Settings:** the defaults apply (drive lock on, gamepad control on).

```bash
pio run -e controller_devkit -t upload
```

**Plug-in procedure.** Everything is controlled by how many times you plug it in, unplugging each
time within 5 s. A plug-in is recorded about 0.3 s after power-on, before Bluetooth starts, so
quick plug-ins count.

| Plug-ins | What happens |
|---|---|
| 1 (normal) | Connects to the saved manifold, retrying forever until it does. If none is saved, it pairs with the first 3P it finds and remembers it until a reset. |
| 3 | Controller pairing for 60 s, to add another controller (up to 4) |
| 5 | Reset: forgets the manifold and every paired controller |

- **First controller:** while no controller is paired and the manifold is connected, controller
  pairing stays open with no time limit. On the very first plug-in it therefore pairs the
  manifold, then the first pad you put in pairing mode, with no procedure.
- **Plug-in counter:** each boot adds 1 to `quick_boot_num` in flash, and the value goes back to 0
  once the board has been up for 5 s.

**Status LED** (GPIO2, the blue LED on most DevKit V1 boards). Boards without one, such as the
official DevKitC, can build with `-D STATUS_LED_PIN=-1`.

| LED | Meaning |
|---|---|
| 1 blink per second | Searching for, pairing with or connecting to the manifold |
| 2 quick blinks, pause (once per second) | Controller pairing open |
| Solid | Running: manifold connected and in control |
| 10 blinks per second for 10 s | Reset done (manifold and controllers forgotten) |

The serial log (115200 baud) shows the plug-in count, the link state and controller events.

**Tested so far** (on a DevKit with an ESP32-D0WD-V3):
- With the simulated manifold: the plug-in counter, 3-plug-in pairing and its timeout, the
  5-plug-in reset, and automatic pairing for the first pad.
- With the real build and a bench manifold: it finds, saves and reconnects to the manifold and
  takes control, the 5-plug-in reset works, and a DualSense pairs automatically as the first pad
  (the LED goes solid right away) and its sticks reach the valve mapper.
- Not yet tested: classic pads other than the DualSense, BLE pads, and more than one pad at once.

## Flavors: 3P and DOWN

One firmware image speaks one manifold protocol. Builds are 3P unless they define `FLAVOR_DOWN`:

| Build flag | Manifold | Protocol code |
|---|---|---|
| (none) | Air Lift Performance 3P / 3H | `lib/mlink` |
| `-D FLAVOR_DOWN` | manifolds built on the "DOWN" BLE module, sold under the Airtekk name among others | `lib/down` |

The `*_down` envs add `-D FLAVOR_DOWN`; every other env is 3P. Each flavor remembers its own
paired manifold, so switching builds never dials the other kind.

> **DOWN is untested on real hardware.** It is written from the module's documented behaviour and
> checked only against the simulator and the unit tests. Not affiliated with or endorsed by
> Airtekk or the module's maker. The settings bits (ignition, presets enabled, drop on ignition
> off) may turn out to be inverted on a real module.

| DOWN manifold settings | DOWN diagnostics |
|---|---|
| ![](docs/screenshots/down_manifold.png) | ![](docs/screenshots/down_diagnostics.png) |

What the DOWN build does:

| | 3P | DOWN |
|---|---|---|
| Finds the manifold by | MLDP service UUID | advertised name `DOWN`, or service data `FFE1` |
| Link | one MLDP characteristic | notify `FFF1`, write `FFF2` (with response, one frame per write) |
| Authorisation | client ID, pairing mode | none |
| Live data | pressures, heights, tank, faults, accelerometer | pressure per corner and tank (whole psi) |
| Manual control | corner bits, sent every 250 ms | one command per corner or axle, repeated every 200 ms while held |
| Presets | 5 height + 5 pressure | 5 pressure presets, read from the module; apply has a 3 s cooldown |
| Calibration | wizard | none (saving a preset stores the current pressures) |
| Extra | settings records, compressor | lie down now, ignition-on preset, presets enabled, drop on ignition off, PIN |

DOWN wire format, in short: every frame is a header byte, its payload and a checksum (the sum of the
earlier bytes, modulo 256). The header sets the length: `02` commands (4 bytes), `04` settings
write (6), `06` telemetry (8), `84` settings record (6), `85` slot record (7; slots 1-5 are
presets, slot 6 the PIN). On connect the controller only reads (PIN state, settings, the five
presets); it writes to the module only when you save a preset, change a DOWN setting or set the
PIN.

## Layout

```
lib/mlink/        portable C++: protocol, session (keep-alive, requests), calibration wizard, simulator,
                 gamepad mapper and manual-control arbiter (3P flavor)
lib/down/        portable C++: DOWN-module protocol, session and simulator (DOWN flavor)
lib/ws2p8/       Waveshare board driver (from OAS-Man device_libs/ws2p8)
src/board/       power key, backlight, battery
src/link/        BTstack link (GATT profile per flavor), simulator link, BLE task (owns the session)
src/gamepad/     Bluepad32 glue: paired-pad list, pairing, relay into the session
src/app/         bridge (UI <-> BLE task snapshots and commands), NVS prefs
src/ui/          LVGL UI: home, presets, settings, calibration overlay
src/devkit/      headless DevKit main: plug-in counter, status LED (replaces src/main.cpp, ui/, board/)
test/test_mlink/  Unity tests; vectors.h is generated from baggd-ble by tools/gen_vectors.ts
test/test_down/   Unity tests for lib/down
tools/           vector generator, UI preview, native static-link script
```

Threading:
- LVGL runs only on the Arduino loop task.
- The BLE task owns `mlink::Session` and `mlink::CalibrationWizard` (or `down::Session`), and polls the gamepads
  (`BP32.update()`), so pad input and touch input reach the session on one thread.
- BTstack runs its own loop on the main task. Every BTstack call is posted to it with
  `btstack_run_loop_execute_on_main_thread`, and results come back through queues.
- The two talk only through `src/app/bridge` (state snapshots one way, commands the other), the
  same rule the OAS-Man controller follows.

## License

GPL-3.0 (includes the OAS-Man Waveshare driver code). See [LICENSE](LICENSE).
