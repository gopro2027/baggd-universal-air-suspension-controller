import * as down from './down/protocol.ts';

export * from './protocol.ts';
export * from './suspension.ts';
export * from './gatt.ts';
export { ManifoldClient, pgnName } from './client.ts';
export type { ManifoldClientOptions } from './client.ts';
export { GamepadMapper, ManualArbiter, PadButton, PadDpad, PadMisc, neutralPad } from './gamepad.ts';
export type { GamepadState, MapperOutput, ManualTargetRef } from './gamepad.ts';

/** DOWN (Airtekk) wire protocol: down.buildJog, down.FrameParser, ... */
export { down };
export { DownClient } from './down/client.ts';
export type { DownClientOptions } from './down/client.ts';
export { DownSession, cornerMask } from './down/session.ts';
export type { DownSessionState } from './down/session.ts';
export { DownSimulator, createDownSimulator } from './down/simulator.ts';
export type { DownSimulatorOptions } from './down/simulator.ts';

export { connectWebBluetooth, webBluetoothAvailable } from './transports/webBluetooth.ts';
export { connectBleManager, scanManifolds } from './transports/bleManager.ts';
export type { BleManagerLike, FoundManifold } from './transports/bleManager.ts';
export { createSimulator } from './transports/simulator.ts';
export type { SimulatorOptions } from './transports/simulator.ts';
