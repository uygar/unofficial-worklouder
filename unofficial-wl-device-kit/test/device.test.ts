import assert from "node:assert/strict";
import { test } from "node:test";

import { Device } from "../src/device.ts";
import { CHUNK_BYTES, planChunks } from "../src/files.ts";
import { PRODUCTS, WORK_LOUDER_VID, identifyProduct } from "../src/products.ts";

/** Stands in for an RpcSession: records calls and answers from a script. */
class FakeSession {
    calls: Array<{ method: string; params: unknown }> = [];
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

test("planChunks cuts 3072-byte pieces whose base64 is at most 4096 characters", () => {
    const data = new Uint8Array(7000).map((_, i) => i % 251);
    const chunks = planChunks(data);
    assert.deepEqual(chunks.map((c) => c.offset), [0, CHUNK_BYTES, CHUNK_BYTES * 2]);
    assert.deepEqual(chunks.map((c) => c.last), [false, false, true]);
    assert.ok(chunks.every((c) => c.base64.length <= 4096));
    assert.equal(chunks[0].base64.length, 4096);
    const rebuilt = Buffer.concat(chunks.map((c) => Buffer.from(c.base64, "base64")));
    assert.deepEqual([...rebuilt], [...data]);
});

test("planChunks yields a single final chunk for empty data", () => {
    assert.deepEqual(planChunks(new Uint8Array(0)), [{ offset: 0, base64: "", last: true }]);
});

test("writeFile sends fs.writebin per chunk with offset, append and completed", async () => {
    const session = new FakeSession();
    const device = new Device(session);
    await device.writeFile("/keymap.json", new Uint8Array(4000));
    assert.deepEqual(session.calls.map((c) => c.method), ["fs.writebin", "fs.writebin"]);
    const [a, b] = session.calls.map((c) => c.params as any);
    assert.deepEqual({ file: a.file, offset: a.offset, append: a.append, completed: a.completed },
        { file: "/keymap.json", offset: 0, append: true, completed: false });
    assert.deepEqual({ offset: b.offset, completed: b.completed }, { offset: CHUNK_BYTES, completed: true });
    assert.equal("tx" in a, false, "no transaction field unless one was given");
});

test("writeFiles wraps the writes in one transaction", async () => {
    const session = new FakeSession((method) => (method === "fs.txbegin" ? { tx: 9 } : null));
    const device = new Device(session);
    await device.writeFiles([
        { file: "/keymap.json", data: new Uint8Array(10) },
        { file: "/smart_actions.json", data: new Uint8Array(10) },
    ]);
    assert.deepEqual(session.calls.map((c) => c.method), ["fs.txbegin", "fs.writebin", "fs.writebin", "fs.txcommit"]);
    assert.equal((session.calls[1].params as any).tx, 9);
    assert.deepEqual(session.calls[3].params, { tx: 9 });
});

test("readFile keeps asking for chunks until total_size is reached", async () => {
    const content = Buffer.from("k".repeat(CHUNK_BYTES + 100));
    const session = new FakeSession((method, params) => {
        assert.equal(method, "fs.readbin");
        const piece = content.subarray(params.offset, params.offset + params.len);
        return { total_size: content.length, data: piece.toString("base64") };
    });
    const device = new Device(session);
    const data = await device.readFile("/keymap.json");
    assert.equal(Buffer.from(data).toString(), content.toString());
    assert.deepEqual(session.calls.map((c) => (c.params as any).offset), [0, CHUNK_BYTES]);
});

test("simple commands map to their method names and parameters", async () => {
    const session = new FakeSession((method) => (method === "sys.version" ? "0.7.0" : {}));
    const device = new Device(session);
    assert.equal(await device.firmwareVersion(), "0.7.0");
    await device.selectLayer(1, 2);
    await device.setName("desk");
    await device.listFiles({ path: "/", recursive: true });
    await device.rebootToBootloader();
    assert.deepEqual(session.calls.slice(1), [
        { method: "kb.pl.set", params: { p: 1, l: 2 } },
        { method: "device.name", params: { name: "desk" } },
        { method: "fs.list", params: { path: "/", rec: true, checksum: true } },
        { method: "sys.bootloader", params: null },
    ]);
});

test("the product table identifies devices by USB product id", () => {
    assert.equal(WORK_LOUDER_VID, 0x303a);
    assert.equal(identifyProduct(0x8297)?.id, "creator_micro_v2_base");
    assert.equal(identifyProduct(0x8298)?.id, "creator_micro_v2_pro");
    assert.equal(identifyProduct(0x8360)?.id, "codex_micro");
    assert.equal(identifyProduct(0x82e3)?.layout, "iso");
    assert.equal(identifyProduct(0x1234), undefined);
    assert.equal(new Set(PRODUCTS.map((p) => p.pid)).size, PRODUCTS.length, "no duplicate product ids");
});
