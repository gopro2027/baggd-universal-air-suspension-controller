# baggd-ble

A TypeScript client for the BLE protocols spoken by Air Lift Performance 3P/3H manifolds and DOWN
(Airtekk) manifold modules. It has no dependencies and runs in the browser (Web Bluetooth) or React
Native (`react-native-ble-manager`). Unofficial, and not affiliated with or endorsed by Air Lift
Company or any DOWN/Airtekk vendor.

> This TypeScript client hasn't been run against real hardware yet. The C++ version in
> [`../../firmware`](../../firmware) has, for 3P only: connection, authorisation (with the manifold
> in pairing mode) and manual valve control work on a bench manifold. Nothing has been tested on a
> DOWN module; the DOWN settings bit polarity in particular is unverified.

## Layout

| File | What |
|---|---|
| `src/suspension.ts` | Brand-agnostic types: `SuspensionClient`, `ManifoldState`, `ManifoldTransport`, `Capabilities`, `LoggedFrame` |
| `src/gatt.ts` | GATT profiles of both brands, `detectBrand()` from advertising data |
| `src/protocol.ts` | 3P: UUIDs, framing, checksum, streaming `FrameParser`, message builders and decoders |
| `src/client.ts` | 3P `ManifoldClient`: authorisation, the 250 ms keep-alive/control loop, request/response with retries, live state |
| `src/down/protocol.ts` | DOWN: frames, builders, decoders, settings record, `FrameParser` (exported as `down`) |
| `src/down/session.ts` | DOWN `DownSession`: start-up reads, 100 ms jog repeat, presets with cooldown, saves with read-back. Time is passed in, so it is testable |
| `src/gamepad.ts` | `GamepadMapper` (pad buttons and sticks to corners, baggd Buddy's layout) and `ManualArbiter` (merges touch and pads into one manual request). Port of the firmware's `mlink_gamepad` |
| `src/down/client.ts` | `DownClient`: a `DownSession` on real timers behind the `SuspensionClient` interface |
| `src/transports/webBluetooth.ts` | Transport for Chrome/Edge (desktop and Android); one chooser lists both brands |
| `src/transports/bleManager.ts` | Transport for React Native via `react-native-ble-manager` (scan + connect) |
| `src/transports/simulator.ts`, `src/down/simulator.ts` | Fake 3P manifold and fake DOWN module that speak the real wire protocols |
| `test/protocol.test.ts`, `test/down.test.ts`, `test/gamepad.test.ts` | Framing against reference vectors, parser robustness, end-to-end runs against both simulators |

The C++ firmware has its own port of both protocols. `firmware/tools/gen_vectors.ts` writes test
vectors from this package and the firmware's native tests check that the C++ builds the same bytes.

```bash
npm install
npm test         # node >= 22.6 (uses --experimental-strip-types)
npm run typecheck
```

## Usage

Both clients implement `SuspensionClient`, so a UI can drive either one:

```ts
import { ManifoldClient, DownClient, Direction, Corner, connectWebBluetooth } from 'baggd-ble';
import type { SuspensionClient } from 'baggd-ble';

// Must run inside a click handler. Lists 3P and DOWN devices; the brand is detected on connect.
const transport = await connectWebBluetooth();
const client: SuspensionClient =
  transport.brand === '3p'
    ? new ManifoldClient(transport, { clientId: 'a1b2c3d4', log: console.log })
    : new DownClient(transport, { log: console.log });

client.subscribe((s) => {
  console.log('psi', s.pressure?.map((p) => p / 10), 'tank', (s.analog?.tank ?? 0) / 10);
});

if (!(await client.start())) throw new Error('manifold rejected us or never answered');

await client.recallPreset(2);                                    // preset button 3
await client.startManual([Corner.LF, Corner.RF], Direction.UP); // hold "front up"
await client.stopManual();                                       // release
await client.savePreset(1, [500, 500, 480, 480]);
```

`client.capabilities` says what the brand has (height sensors, faults, versions, client ID, lie
down, module settings, PIN). DOWN-only state is in `state.down`, and `DownClient` adds `lieDown()`,
`setIgnition()`, `setGearEnabled()`, `setDropOnIgnitionOff()` and `setPin()`.

React Native (with a development build; `react-native-ble-manager` is not in Expo Go):

```ts
import BleManager from 'react-native-ble-manager';
import { scanManifolds, connectBleManager, ManifoldClient } from 'baggd-ble';

await BleManager.start({ showAlert: false });
const stop = scanManifolds(BleManager, (d) => console.log(d.name, d.brand, d.rssi));
// ... later, for the device the user picked:
const transport = await connectBleManager(BleManager, device.id, device.brand, () => console.log('lost'));
```

### Things to know

- **3P:** keep one stable `clientId` per install, e.g. a random 8-char hex string kept in storage.
  The manifold may remember which IDs it has authorised.
- **Manual control is "hold to run".** The 3P client repeats the manual frame every 500 ms
  (alternating with status frames); the DOWN client repeats jogs every 100 ms and sends nothing on
  release. Always call `stopManual()` on button release *and* on unmount or disconnect.
- **DOWN** has no login and no keep-alive. On connect the client only reads (PIN state, settings,
  the five gears); it never writes persistent state unless asked to. Preset recall has a 3 s cooldown.
- **Units:** pressure is 0.1 psi, height is 0.1 % of calibrated travel (0–1000). DOWN reports whole
  psi, scaled ×10 to match.
- `client.onLog()` gives every frame sent and received, labelled. For 3P, `new FrameParser(cb,
  null)` accepts frames from any source, e.g. to decode a sniffed capture.

## Verifying against hardware (3P)

1. On an Android phone with the official app, turn on *Developer options → Enable Bluetooth HCI
   snoop log*. Use the app (connect, recall a preset, raise and lower), then pull the log with
   `adb bugreport`.
2. Open it in Wireshark and filter `btatt.handle` for the MLDP data characteristic. Paste the
   write and notify payloads into `FrameParser(cb, null)` to decode them.
3. Compare with what this client sends, especially the CONNECT exchange and the keep-alive timing.
