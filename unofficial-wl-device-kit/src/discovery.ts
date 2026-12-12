// Finding connected devices.

import { MANUFACTURER_NAMES, VENDOR_USAGE_PAGE, WORK_LOUDER_VID, identifyProduct } from "./products.ts";
import type { Product } from "./products.ts";

export interface FoundDevice {
    /** Pass this to HidTransport.open(). */
    path: string;
    pid: number;
    product: Product | undefined;
    serialNumber: string | undefined;
    /** True when the HID connection is over USB; false means Bluetooth. */
    usb: boolean;
}

export interface FoundSerialPort {
    path: string;
    pid: number | undefined;
    serialNumber: string | undefined;
}

/** Devices whose vendor HID interface is visible to this machine. */
export async function listDevices(): Promise<FoundDevice[]> {
    const hid: any = await import("node-hid");
    const all: any[] = await hid.devicesAsync();
    return all
        .filter((d) =>
            d.vendorId === WORK_LOUDER_VID &&
            d.usagePage === VENDOR_USAGE_PAGE &&
            typeof d.path === "string" &&
            (!d.manufacturer || MANUFACTURER_NAMES.some((name) => d.manufacturer.includes(name))))
        .map((d) => ({
            path: d.path,
            pid: d.productId,
            product: identifyProduct(d.productId),
            serialNumber: d.serialNumber || undefined,
            usb: ((d.release ?? 0) & 0x0003) === 0,
        }));
}

/**
 * Serial ports with the vendor id. A device in ROM download mode shows up here; so
 * does anything else built on an Espressif chip, so check before flashing.
 */
export async function listSerialPorts(): Promise<FoundSerialPort[]> {
    const { SerialPort }: any = await import("serialport");
    const ports: any[] = await SerialPort.list();
    return ports
        .filter((p) => parseInt(p.vendorId ?? "", 16) === WORK_LOUDER_VID)
        .map((p) => ({
            path: p.path,
            pid: p.productId ? parseInt(p.productId, 16) : undefined,
            serialNumber: p.serialNumber || undefined,
        }));
}
