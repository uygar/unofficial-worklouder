// The commands a Work Louder device understands, as methods.

import { crc32 } from "node:zlib";

import { CHUNK_BYTES, planChunks } from "./files.ts";
import { COVER_CHUNK_BYTES, COVER_STOP } from "./media.ts";
import type { CoverOutcome, DeviceApp, MediaInfo, MediaState } from "./media.ts";
import { RpcTimeoutError } from "./rpc.ts";
import type { NotificationHandler } from "./rpc.ts";

/** What Device needs from an RPC session; RpcSession satisfies it. */
export interface Session {
    call(method: string, params?: unknown): Promise<unknown>;
    onNotification(handler: NotificationHandler): void;
}

export interface FileEntry {
    name: string;
    size: number;
    checksum?: string | number;
}

export interface FilePayload {
    file: string;
    data: Uint8Array | string;
}

/** Lighting effects by the number the device uses for them. */
export const LightingEffect = {
    off: 0,
    solid: 1,
    snake: 2,
    rainbow: 3,
    breath: 4,
    gradient: 5,
    shallowBreath: 6,
} as const;

/** The effects the device accepts for smart-action key lighting. */
export interface SmartActionLighting {
    /** Smart-action ids, each a positive integer. */
    ids: number[];
    /** 0xRRGGBB. */
    color?: number;
    /** 0 to 1. */
    brightness?: number;
    effect?: number;
    /** 0 to 1. */
    speed?: number;
}

/** One settable field of `kb.sa.rgb`: our name, the key on the wire, and what the device accepts. */
interface SmartActionField {
    name: "color" | "brightness" | "effect" | "speed";
    wire: string;
    accepts(value: number): boolean;
    expected: string;
}

const isFraction = (value: number) => value >= 0 && value <= 1;

const SMART_ACTION_FIELDS: readonly SmartActionField[] = [
    { name: "color", wire: "c", accepts: (value) => value === (value & 0xffffff), expected: "0xRRGGBB" },
    { name: "brightness", wire: "b", accepts: isFraction, expected: "0 to 1" },
    {
        name: "effect",
        wire: "e",
        accepts: (value) => ["solid", "rainbow", "breath", "shallowBreath"]
            .some((effect) => LightingEffect[effect as keyof typeof LightingEffect] === value),
        expected: "solid, rainbow, breath or shallowBreath",
    },
    { name: "speed", wire: "s", accepts: isFraction, expected: "0 to 1" },
];

function checked(field: SmartActionField, value: number): number {
    if (!field.accepts(value)) {
        throw new RangeError(`${field.name} is ${value}, expected ${field.expected}`);
    }
    return value;
}

const asBytes = (data: Uint8Array | string) => (typeof data === "string" ? new TextEncoder().encode(data) : data);
const toBase64 = (bytes: Uint8Array) => Buffer.from(bytes.buffer, bytes.byteOffset, bytes.byteLength).toString("base64");
function acknowledgedOffset(reply: unknown): number {
    const offset = (reply as { offset?: unknown } | null)?.offset;
    if (typeof offset !== "number" || !Number.isInteger(offset)) {
        throw new Error("device sent no usable acknowledgement for the media cover");
    }
    return offset;
}

export class Device {
    private readonly session: Session;

    constructor(session: Session) {
        this.session = session;
    }

    /** Sends any command by name; use this for commands without a method here. */
    call(method: string, params?: unknown): Promise<unknown> {
        return this.session.call(method, params);
    }

    /** Receives what the device sends on its own: layer changes, smart actions, and so on. */
    onNotification(handler: NotificationHandler): void {
        this.session.onNotification(handler);
    }

    // --- identity and state -------------------------------------------------------

    async firmwareVersion(): Promise<string> {
        return String(await this.session.call("sys.version"));
    }

    /** Device status; includes `version`, `profile_index` and `layer_index`. */
    status(): Promise<unknown> {
        return this.session.call("device.status");
    }

    name(): Promise<unknown> {
        return this.session.call("device.name");
    }

    setName(name: string): Promise<unknown> {
        return this.session.call("device.name", { name });
    }

    selectLayer(profile: number, layer: number): Promise<unknown> {
        return this.session.call("kb.pl.set", { p: profile, l: layer });
    }

    // --- lighting and host integration -------------------------------------------

    /** Shows a lighting configuration without saving it. */
    previewLighting(config: unknown): Promise<unknown> {
        return this.session.call("lights.preview", config);
    }

    /** Sets the lighting of the keys bound to the given smart actions. At least one of the optional fields is required. */
    async setSmartActionLighting(lighting: SmartActionLighting): Promise<unknown> {
        const targets = new Set(lighting.ids);
        for (const id of targets) {
            if (!(Number.isSafeInteger(id) && id > 0)) {
                throw new RangeError(`not a smart-action id: ${id}`);
            }
        }
        const changes = SMART_ACTION_FIELDS
            .filter((field) => lighting[field.name] !== undefined)
            .map((field) => [field.wire, checked(field, lighting[field.name] as number)]);
        if (targets.size === 0 || changes.length === 0) {
            throw new RangeError("name at least one smart action and one setting to change");
        }
        return this.session.call("kb.sa.rgb", { sa: [...targets], ...Object.fromEntries(changes) });
    }

    /** Tells the device which host application has focus, so linked profiles can follow it. */
    reportFocusedApp(app: unknown): Promise<unknown> {
        return this.session.call("host.focused_app", app);
    }

    // --- files -----------------------------------------------------------------------

    async listFiles(options: { path?: string; recursive?: boolean } = {}): Promise<FileEntry[]> {
        const result = await this.session.call("fs.list", {
            path: options.path,
            rec: options.recursive,
            checksum: true,
        });
        return Array.isArray(result) ? (result as FileEntry[]) : [];
    }

    async readFile(file: string): Promise<Uint8Array> {
        const pieces: Buffer[] = [];
        let offset = 0;
        let total = Infinity;
        while (offset < total) {
            const reply = (await this.session.call("fs.readbin", { file, offset, len: CHUNK_BYTES })) as
                { total_size?: unknown; data?: unknown } | null;
            if (!reply || typeof reply.total_size !== "number" || typeof reply.data !== "string") {
                throw new Error(`unexpected reply while reading ${file}`);
            }
            total = reply.total_size;
            const piece = Buffer.from(reply.data, "base64");
            if (piece.length === 0) {
                break;
            }
            pieces.push(piece);
            offset += piece.length;
        }
        return new Uint8Array(Buffer.concat(pieces));
    }

    async readTextFile(file: string): Promise<string> {
        return new TextDecoder().decode(await this.readFile(file));
    }

    /** Writes a whole file in chunks. Pass a transaction id to make it part of a grouped write. */
    async writeFile(file: string, data: Uint8Array | string, transaction?: number): Promise<void> {
        for (const chunk of planChunks(asBytes(data))) {
            const params: Record<string, unknown> = {
                file,
                data: chunk.base64,
                offset: chunk.offset,
                append: true,
                completed: chunk.last,
            };
            if (transaction !== undefined) {
                params.tx = transaction;
            }
            await this.session.call("fs.writebin", params);
        }
    }

    /** Writes several files so that the device applies them together. */
    async writeFiles(files: FilePayload[]): Promise<void> {
        const transaction = await this.beginTransaction();
        for (const { file, data } of files) {
            await this.writeFile(file, data, transaction);
        }
        await this.commitTransaction(transaction);
    }

    async beginTransaction(): Promise<number> {
        const reply = (await this.session.call("fs.txbegin")) as { tx?: unknown } | null;
        if (!reply || typeof reply.tx !== "number") {
            throw new Error("device did not return a transaction id");
        }
        return reply.tx;
    }

    commitTransaction(transaction: number): Promise<unknown> {
        return this.session.call("fs.txcommit", { tx: transaction });
    }

    deleteFile(file: string): Promise<unknown> {
        return this.session.call("fs.delete", { file });
    }

    removeFolder(path: string): Promise<unknown> {
        return this.session.call("fs.rmdir", { path });
    }

    // --- devices with a display ------------------------------------------------------

    /** Name of the screen the device is showing. */
    async activeScreen(): Promise<string> {
        const reply = (await this.session.call("ui.active_screen")) as { screen_name?: unknown } | null;
        if (!reply || typeof reply.screen_name !== "string") {
            throw new Error("device did not report a screen name");
        }
        return reply.screen_name;
    }

    setHomeAccentColor(color: string): Promise<unknown> {
        return this.session.call("ui.home_accent_color", { color });
    }

    /** Apps currently running on the device. */
    listActiveApps(): Promise<DeviceApp[]> {
        return this.listApps("appmgr.list_active");
    }

    /** Apps installed on the device. */
    listInstalledApps(): Promise<DeviceApp[]> {
        return this.listApps("appmgr.list_installed");
    }

    private async listApps(method: string): Promise<DeviceApp[]> {
        const reply = await this.session.call(method);
        if (!Array.isArray(reply)) {
            throw new Error(`unexpected reply to ${method}`);
        }
        return reply.map((app: any) => ({ bundleId: app.bundle, name: app.name, native: app.native }));
    }

    /** Shows track details on the device's media player. */
    showMediaInfo(info: MediaInfo): Promise<unknown> {
        return this.session.call("mp.write_info", {
            song_title: info.title,
            artist: info.artist,
            total_duration: info.duration,
            elapsed: info.elapsed,
            is_playing: info.playing,
        });
    }

    /** Sends artwork for the media player. The bytes must already be in the image format the device expects. */
    async writeMediaArtwork(data: Uint8Array): Promise<void> {
        for (const chunk of planChunks(data)) {
            await this.session.call("mp.write_artwork", { data: chunk.base64, offset: chunk.offset, size: data.length });
        }
    }

    /**
     * Answers a media state request from the device (the `media.state.get` notification).
     * `query` and `revision` come from that request; returns the revision the device acknowledged.
     */
    async updateMediaState(query: number, revision: number, state: MediaState): Promise<number> {
        const reply = (await this.session.call("media.state.update", { q: query, r: revision, ...state })) as
            { r?: unknown } | null;
        if (!reply || typeof reply.r !== "number" || !Number.isInteger(reply.r) || reply.r < 0) {
            throw new Error("device did not acknowledge a media state revision");
        }
        return reply.r;
    }

    /**
     * Sends a cover image the device asked for (the `media.cover.get` notification), in
     * acknowledged chunks. The device is first asked how much it already has, so an
     * interrupted transfer resumes. The bytes must already be in the device's image format.
     */
    async sendMediaCover(key: number, data: Uint8Array, options: { offset?: number } = {}): Promise<CoverOutcome> {
        const start = options.offset ?? 0;
        let next = acknowledgedOffset(await this.session.call("media.cover.chunk", { key, offset: start, size: 0, crc: 0 }));
        if (next === COVER_STOP) {
            return { offset: start, stopped: true };
        }
        const size = data.length;
        if (next < 0 || next > size) {
            throw new Error("device acknowledged an offset outside the image");
        }
        const crc = crc32(data);
        while (next < size) {
            const end = Math.min(next + COVER_CHUNK_BYTES, size);
            const reply = await this.session.call("media.cover.chunk", {
                key, offset: next, size, crc, data: toBase64(data.subarray(next, end)),
            });
            const acknowledged = acknowledgedOffset(reply);
            if (acknowledged === COVER_STOP) {
                return { offset: next, stopped: true };
            }
            if (acknowledged <= next || acknowledged > end) {
                throw new Error("device acknowledged an offset that does not advance the transfer");
            }
            next = acknowledged;
        }
        return { offset: next, stopped: false };
    }

    // --- maintenance -----------------------------------------------------------------

    startSelfTest(): Promise<unknown> {
        return this.session.call("sys.selftest");
    }

    /**
     * Reboots into the ESP32 ROM download mode. The device usually drops off the bus
     * before it can answer, so a missing reply counts as success.
     */
    async rebootToBootloader(): Promise<void> {
        try {
            await this.session.call("sys.bootloader");
        } catch (err) {
            if (!(err instanceof RpcTimeoutError)) {
                throw err;
            }
        }
    }
}
