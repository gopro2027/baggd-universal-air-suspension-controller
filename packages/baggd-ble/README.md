# baggd-ble

A TypeScript client for the BLE protocol spoken by Air Lift Performance 3P/3H manifolds. It has
no dependencies and runs in React (Web Bluetooth) or React Native (`react-native-ble-plx`).
Unofficial, and not affiliated with or endorsed by Air Lift Company.

> This TypeScript client hasn't been run against real hardware yet. The C++ version in
> [`../../firmware`](../../firmware) has: connection, authorisation (with the manifold in pairing
> mode) and manual valve control work on a bench manifold.

## Layout

| File | What |
|---|---|
| `src/protocol.ts` | UUIDs, framing, checksum, streaming `FrameParser`, message builders and decoders |
| `src/client.ts` | `ManifoldClient`: authorisation, the 250 ms keep-alive/control loop, request/response with retries, live state |
| `src/transports/webBluetooth.ts` | Transport for Chrome/Edge (desktop and Android) |
| `src/transports/reactNativeBlePlx.ts` | Transport for React Native |
| `test/protocol.test.ts` | Framing against a reference encoder and fixed vectors, parser robustness, plus an end-to-end run against a simulated ECU |

```bash
npm install
npm test         # node >= 22.6 (uses --experimental-strip-types)
npm run typecheck
```

## Usage

```ts
import { ManifoldClient, Direction, Corner } from 'baggd-ble';
import { connectWebBluetooth } from 'baggd-ble/src/transports/webBluetooth';

// Must run inside a click handler
const transport = await connectWebBluetooth();
const client = new ManifoldClient(transport, { clientId: 'a1b2c3d4', log: console.log });

client.subscribe((s) => {
  console.log('psi', s.pressure?.map((p) => p / 10), 'tank', (s.analog?.tank ?? 0) / 10);
});

if (!(await client.start())) throw new Error('manifold rejected us');

await client.recallPreset(2);                               // preset button 3
await client.startManual([Corner.LF, Corner.RF], Direction.UP); // hold "front up"
await client.stopManual();                                  // release
await client.savePreset(1, [500, 500, 480, 480], 'height');
```

React Native:

```ts
import { BleManager } from 'react-native-ble-plx';
import { scanForManifold, connectBlePlx } from 'baggd-ble/src/transports/reactNativeBlePlx';

const device = await scanForManifold(new BleManager());
const client = new ManifoldClient(await connectBlePlx(device), { clientId: 'a1b2c3d4' });
```

A minimal React hook:

```tsx
function useManifold(client: ManifoldClient | null) {
  const [state, setState] = useState<ManifoldState | null>(null);
  useEffect(() => client?.subscribe((s) => setState({ ...s })), [client]);
  return state;
}
```

### Things to know

- Keep **one stable `clientId`** per install, e.g. a random 8-char hex string kept in storage. The
  manifold may remember which IDs it has authorised.
- Manual control is "hold to run". The client repeats the manual frame every 500 ms (alternating
  with status frames) until `stopManual()`. Always call `stopManual()` on button release *and* on
  unmount or disconnect.
- Units: pressure is 0.1 psi, height is 0.1 % of calibrated travel (0–1000).
- `client.onFrame()` gives you every decoded frame, which helps when exploring messages this client
  doesn't use. `new FrameParser(cb, null)` accepts frames from any source, e.g. to decode a sniffed
  phone→ECU capture.

## Verifying against hardware

1. On an Android phone with the official app, turn on *Developer options → Enable Bluetooth HCI
   snoop log*. Use the app (connect, recall a preset, raise and lower), then pull the log with
   `adb bugreport`.
2. Open it in Wireshark and filter `btatt.handle` for the MLDP data characteristic. Paste the
   write and notify payloads into `FrameParser(cb, null)` to decode them.
3. Compare with what this client sends, especially the CONNECT exchange and the keep-alive timing.
