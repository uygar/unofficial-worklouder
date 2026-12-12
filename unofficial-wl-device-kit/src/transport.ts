// Ways of carrying text to and from a device.
//
// The native modules (node-hid, serialport) are loaded only when a transport is
// opened, so the rest of the library works, and is testable, without them.

import { Channel, decodeReport, encodeReports } from "./framing.ts";

export interface Transport {
    /** Sends one complete message. */
    send(text: string): Promise<void>;
    /** Registers the receiver for incoming RPC text. Fragments arrive as they come off the wire. */
    onText(listener: (text: string) => void): void;
    close(): Promise<void>;
}

/** The vendor HID interface: 64-byte reports, see framing.ts. */
export class HidTransport implements Transport {
    private listener: (text: string) => void = () => {};
    private debugListener: (text: string) => void = () => {};
    private readonly decoder = new TextDecoder();
    private readonly device: any;

    private constructor(device: any) {
        this.device = device;
        device.on("data", (data: Uint8Array) => {
            const report = decodeReport(data);
            if (!report) {
                return;
            }
            const text = this.decoder.decode(report.payload, { stream: true });
            (report.channel === Channel.rpc ? this.listener : this.debugListener)(text);
        });
    }

    /** Opens a device by the path that discovery reported. */
    static async open(path: string): Promise<HidTransport> {
        const hid: any = await import("node-hid");
        const device = await hid.HIDAsync.open(path, { nonExclusive: true });
        return new HidTransport(device);
    }

    async send(text: string): Promise<void> {
        for (const report of encodeReports(text)) {
            await this.device.write(Buffer.from(report));
        }
    }

    onText(listener: (text: string) => void): void {
        this.listener = listener;
    }

    /** Receives the firmware's log output, which arrives on its own channel. */
    onDebugText(listener: (text: string) => void): void {
        this.debugListener = listener;
    }

    async close(): Promise<void> {
        await this.device.close();
    }
}

/** A serial port carrying the same JSON text, without report framing. */
export class SerialTransport implements Transport {
    private listener: (text: string) => void = () => {};
    private readonly port: any;

    private constructor(port: any) {
        this.port = port;
        port.on("data", (data: Buffer) => this.listener(data.toString("utf8")));
    }

    static async open(path: string, baudRate = 115200): Promise<SerialTransport> {
        const { SerialPort }: any = await import("serialport");
        const port = new SerialPort({ path, baudRate, autoOpen: false });
        await new Promise<void>((resolve, reject) => port.open((err: Error | null) => (err ? reject(err) : resolve())));
        return new SerialTransport(port);
    }

    send(text: string): Promise<void> {
        return new Promise((resolve, reject) => {
            this.port.write(text, (err: Error | null) => {
                if (err) {
                    reject(err);
                } else {
                    this.port.drain((drainErr: Error | null) => (drainErr ? reject(drainErr) : resolve()));
                }
            });
        });
    }

    onText(listener: (text: string) => void): void {
        this.listener = listener;
    }

    close(): Promise<void> {
        return new Promise((resolve) => this.port.close(() => resolve()));
    }
}
