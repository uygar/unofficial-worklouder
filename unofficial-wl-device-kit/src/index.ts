export * from "./device.ts";
export * from "./discovery.ts";
export * from "./files.ts";
export * from "./flash.ts";
export * from "./framing.ts";
export * from "./media.ts";
export * from "./products.ts";
export * from "./releases.ts";
export * from "./rpc.ts";
export * from "./transport.ts";
export * from "./wire-json.ts";

import { Device } from "./device.ts";
import { RpcSession } from "./rpc.ts";
import type { RpcOptions } from "./rpc.ts";
import { HidTransport } from "./transport.ts";

export interface Connection {
    device: Device;
    session: RpcSession;
    transport: HidTransport;
    close(): Promise<void>;
}

/** Opens a device found by listDevices() and returns a ready-to-use Device. */
export async function connect(path: string, options: RpcOptions = {}): Promise<Connection> {
    const transport = await HidTransport.open(path);
    const session = new RpcSession(transport, options);
    return { device: new Device(session), session, transport, close: () => session.close() };
}
