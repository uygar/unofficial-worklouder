// Backing up and writing firmware through the esptool command-line tool.
//
// The device must already be in ROM download mode (see Device.rebootToBootloader).
// Images are written the way the vendor's updater writes them: one merged image at
// address 0, flash settings kept as in the image, no full erase.

import { spawn } from "node:child_process";

export const FLASH_BAUD = 921_600;
export const FLASH_BYTES = 16 * 1024 * 1024;

export interface FlashOptions {
    /** esptool executable; defaults to `esptool.py` on PATH. */
    esptool?: string;
    chip?: string;
    baud?: number;
}

function runEsptool(port: string, args: string[], options: FlashOptions): Promise<void> {
    const command = options.esptool ?? "esptool.py";
    const full = ["--chip", options.chip ?? "esp32s3", "--port", port, "--baud", String(options.baud ?? FLASH_BAUD), ...args];
    return new Promise((resolve, reject) => {
        const child = spawn(command, full, { stdio: "inherit" });
        child.on("error", reject);
        child.on("exit", (code) => (code === 0 ? resolve() : reject(new Error(`${command} exited with code ${code}`))));
    });
}

/** Reads the whole flash to a file. Do this before writing anything. */
export function backupFlash(port: string, outputPath: string, options: FlashOptions & { bytes?: number } = {}): Promise<void> {
    return runEsptool(port, ["read_flash", "0", String(options.bytes ?? FLASH_BYTES), outputPath], options);
}

/** Writes a merged image at address 0. */
export function writeMergedImage(port: string, imagePath: string, options: FlashOptions = {}): Promise<void> {
    return runEsptool(port, [
        "write_flash", "--flash_mode", "keep", "--flash_freq", "keep", "--flash_size", "keep", "0x0", imagePath,
    ], options);
}
