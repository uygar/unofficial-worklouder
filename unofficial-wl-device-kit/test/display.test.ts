import assert from "node:assert/strict";
import { test } from "node:test";
import { crc32 } from "node:zlib";

import { Device, LightingEffect } from "../src/device.ts";
import { CHUNK_BYTES } from "../src/files.ts";
import { COVER_CHUNK_BYTES, COVER_STOP } from "../src/media.ts";

class FakeSession {
    calls: Array<{ method: string; params: any }> = [];
    private answer: (method: string, params: any) => unknown;
    constructor(answer: (method: string, params: any) => unknown = () => null) {
        this.answer = answer;
    }
    async call(method: string, params?: unknown) {
        this.calls.push({ method, params: params ?? null });
        return this.answer(method, params);
    }
    onNotification() {}
}

test("showMediaInfo sends mp.write_info with the device's field names", async () => {
    const session = new FakeSession();
    await new Device(session).showMediaInfo({ title: "Song", artist: "Band", duration: 200, elapsed: 12, playing: true });
    assert.deepEqual(session.calls, [{
        method: "mp.write_info",
        params: { song_title: "Song", artist: "Band", total_duration: 200, elapsed: 12, is_playing: true },
    }]);
});

test("updateMediaState sends query and revision as q and r and returns the acknowledged revision", async () => {
    const session = new FakeSession(() => ({ r: 8 }));
    const revision = await new Device(session).updateMediaState(3, 7, { title: "Song", playing: false, pos: 5 });
    assert.equal(revision, 8);
    assert.deepEqual(session.calls[0], {
        method: "media.state.update",
        params: { q: 3, r: 7, title: "Song", playing: false, pos: 5 },
    });
});

test("updateMediaState rejects a reply without a revision", async () => {
    const device = new Device(new FakeSession(() => ({})));
    await assert.rejects(device.updateMediaState(1, 1, {}), /revision/);
});

test("writeMediaArtwork sends base64 chunks with their offset and the total size", async () => {
    const session = new FakeSession();
    const data = new Uint8Array(CHUNK_BYTES + 10).fill(7);
    await new Device(session).writeMediaArtwork(data);
    assert.deepEqual(session.calls.map((c) => c.method), ["mp.write_artwork", "mp.write_artwork"]);
    assert.deepEqual(session.calls.map((c) => [c.params.offset, c.params.size]), [[0, data.length], [CHUNK_BYTES, data.length]]);
    assert.equal(Buffer.from(session.calls[1].params.data, "base64").length, 10);
});

test("sendMediaCover probes first, then sends chunks from the acknowledged offset", async () => {
    const data = new Uint8Array(COVER_CHUNK_BYTES * 2 + 100).map((_, i) => i % 200);
    const session = new FakeSession((_method, params) =>
        params.data === undefined ? { offset: 0 } : { offset: params.offset + Buffer.from(params.data, "base64").length });
    const outcome = await new Device(session).sendMediaCover(42, data);

    assert.deepEqual(outcome, { offset: data.length, stopped: false });
    assert.ok(session.calls.every((c) => c.method === "media.cover.chunk"));
    const [probe, ...chunks] = session.calls.map((c) => c.params);
    assert.deepEqual(probe, { key: 42, offset: 0, size: 0, crc: 0 });
    assert.deepEqual(chunks.map((c) => c.offset), [0, COVER_CHUNK_BYTES, COVER_CHUNK_BYTES * 2]);
    assert.ok(chunks.every((c) => c.key === 42 && c.size === data.length && c.crc === crc32(data)));
    const rebuilt = Buffer.concat(chunks.map((c) => Buffer.from(c.data, "base64")));
    assert.deepEqual([...rebuilt], [...data]);
});

test("sendMediaCover resumes where the device says it already is", async () => {
    const data = new Uint8Array(COVER_CHUNK_BYTES + 50);
    const session = new FakeSession((_method, params) =>
        params.data === undefined ? { offset: COVER_CHUNK_BYTES } : { offset: data.length });
    await new Device(session).sendMediaCover(1, data);
    assert.deepEqual(session.calls.map((c) => c.params.offset), [0, COVER_CHUNK_BYTES]);
});

test("sendMediaCover sends nothing more when the device already has the whole image", async () => {
    const data = new Uint8Array(500);
    const session = new FakeSession(() => ({ offset: 500 }));
    const outcome = await new Device(session).sendMediaCover(1, data);
    assert.equal(session.calls.length, 1);
    assert.deepEqual(outcome, { offset: 500, stopped: false });
});

test("sendMediaCover stops when the device declines the transfer", async () => {
    const data = new Uint8Array(COVER_CHUNK_BYTES * 3);
    const session = new FakeSession((_method, params) => (params.data === undefined ? { offset: 0 } : { offset: COVER_STOP }));
    const outcome = await new Device(session).sendMediaCover(1, data);
    assert.equal(session.calls.length, 2);
    assert.equal(outcome.stopped, true);
});

test("sendMediaCover refuses an acknowledgement that does not advance", async () => {
    const data = new Uint8Array(COVER_CHUNK_BYTES * 2);
    const session = new FakeSession(() => ({ offset: 0 }));
    await assert.rejects(new Device(session).sendMediaCover(1, data), /acknowledg/);
});

test("app lists are returned with bundleId, name and native", async () => {
    const session = new FakeSession((method) => method === "appmgr.list_active"
        ? [{ bundle: "com.example.a", name: "A", native: true }]
        : [{ bundle: "com.example.b", name: "B" }]);
    const device = new Device(session);
    assert.deepEqual(await device.listActiveApps(), [{ bundleId: "com.example.a", name: "A", native: true }]);
    assert.deepEqual(await device.listInstalledApps(), [{ bundleId: "com.example.b", name: "B", native: undefined }]);
});

test("screen commands map to ui.active_screen and ui.home_accent_color", async () => {
    const session = new FakeSession((method) => (method === "ui.active_screen" ? { screen_name: "home" } : null));
    const device = new Device(session);
    assert.equal(await device.activeScreen(), "home");
    await device.setHomeAccentColor("#ff8800");
    assert.deepEqual(session.calls[1], { method: "ui.home_accent_color", params: { color: "#ff8800" } });
});

test("setSmartActionLighting sends short keys and removes duplicate ids", async () => {
    const session = new FakeSession();
    await new Device(session).setSmartActionLighting({
        ids: [3, 3, 5], color: 0xff0000, brightness: 0.5, effect: LightingEffect.breath, speed: 1,
    });
    assert.deepEqual(session.calls[0], {
        method: "kb.sa.rgb",
        params: { sa: [3, 5], c: 0xff0000, b: 0.5, e: 4, s: 1 },
    });
});

test("setSmartActionLighting rejects input the device would not accept, before sending", async () => {
    const session = new FakeSession();
    const device = new Device(session);
    await assert.rejects(device.setSmartActionLighting({ ids: [], color: 1 }), RangeError);
    await assert.rejects(device.setSmartActionLighting({ ids: [1] }), RangeError);
    await assert.rejects(device.setSmartActionLighting({ ids: [1], brightness: 2 }), RangeError);
    await assert.rejects(device.setSmartActionLighting({ ids: [1], color: 0x1000000 }), RangeError);
    await assert.rejects(device.setSmartActionLighting({ ids: [1], effect: LightingEffect.snake }), RangeError);
    await assert.rejects(device.setSmartActionLighting({ ids: [0], color: 1 }), RangeError);
    await assert.rejects(device.setSmartActionLighting({ ids: [1.5], color: 1 }), RangeError);
    await assert.rejects(device.setSmartActionLighting({ ids: [1], color: 1.5 }), RangeError);
    await assert.rejects(device.setSmartActionLighting({ ids: [1], color: -1 }), RangeError);
    await assert.rejects(device.setSmartActionLighting({ ids: [1], speed: NaN }), RangeError);
    assert.equal(session.calls.length, 0);
});
