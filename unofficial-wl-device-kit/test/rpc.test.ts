import assert from "node:assert/strict";
import { test } from "node:test";

import { RpcError, RpcSession, RpcTimeoutError } from "../src/rpc.ts";
import type { Transport } from "../src/transport.ts";

/** Records what the session sends and lets a test play the device's replies. */
class FakeTransport implements Transport {
    sent: string[] = [];
    private listener: (text: string) => void = () => {};
    async send(text: string) { this.sent.push(text); }
    onText(listener: (text: string) => void) { this.listener = listener; }
    async close() {}
    reply(text: string) { this.listener(text); }
    lastRequest() { return JSON.parse(this.sent[this.sent.length - 1]); }
}

const tick = () => new Promise((resolve) => setImmediate(resolve));

test("a call sends method, params and id, and resolves with the result", async () => {
    const t = new FakeTransport();
    const session = new RpcSession(t);
    const pending = session.call("fs.read", { file: "/keymap.json" });
    await tick();
    const request = t.lastRequest();
    assert.deepEqual(Object.keys(request).sort(), ["id", "method", "params"]);
    assert.equal(request.method, "fs.read");
    assert.deepEqual(request.params, { file: "/keymap.json" });
    t.reply(JSON.stringify({ id: request.id, result: "{}" }));
    assert.equal(await pending, "{}");
});

test("a call without parameters sends params as null", async () => {
    const t = new FakeTransport();
    const session = new RpcSession(t);
    const pending = session.call("sys.version");
    await tick();
    assert.equal(t.lastRequest().params, null);
    t.reply(JSON.stringify({ id: t.lastRequest().id, result: "0.7.0" }));
    await pending;
});

test("the short id field 'i' is accepted in a response", async () => {
    const t = new FakeTransport();
    const session = new RpcSession(t);
    const pending = session.call("device.status");
    await tick();
    t.reply(JSON.stringify({ i: t.lastRequest().id, result: { version: "0.7.0" } }));
    assert.deepEqual(await pending, { version: "0.7.0" });
});

test("an error response rejects with code, message and data", async () => {
    const t = new FakeTransport();
    const session = new RpcSession(t);
    const pending = session.call("nope");
    await tick();
    t.reply(JSON.stringify({ id: t.lastRequest().id, error: { code: -32601, message: "Method not found", data: 1 } }));
    await assert.rejects(pending, (err: unknown) => {
        assert.ok(err instanceof RpcError);
        assert.equal(err.code, -32601);
        assert.equal(err.message, "Method not found");
        assert.equal(err.data, 1);
        return true;
    });
});

test("only one request is on the wire at a time", async () => {
    const t = new FakeTransport();
    const session = new RpcSession(t);
    const first = session.call("sys.version");
    const second = session.call("device.status");
    await tick();
    assert.equal(t.sent.length, 1, "second request waits for the first reply");
    t.reply(JSON.stringify({ id: t.lastRequest().id, result: "0.7.0" }));
    await first;
    await tick();
    assert.equal(t.sent.length, 2);
    t.reply(JSON.stringify({ id: t.lastRequest().id, result: {} }));
    await second;
});

test("messages the device sends on its own reach the notification handler", async () => {
    const t = new FakeTransport();
    const session = new RpcSession(t);
    const seen: Array<[string, unknown]> = [];
    session.onNotification((method, params) => seen.push([method, params]));
    t.reply('{"method":"kb.pl","params":{"p":0,"l":2}}');
    assert.deepEqual(seen, [["kb.pl", { p: 0, l: 2 }]]);
});

test("a reply split across several transport chunks still resolves", async () => {
    const t = new FakeTransport();
    const session = new RpcSession(t);
    const pending = session.call("sys.version");
    await tick();
    const reply = JSON.stringify({ id: t.lastRequest().id, result: "0.7.0" });
    t.reply(reply.slice(0, 9));
    t.reply(reply.slice(9));
    assert.equal(await pending, "0.7.0");
});

test("a call with no reply times out, and the next call still works", async () => {
    const t = new FakeTransport();
    const session = new RpcSession(t, { timeoutMs: 20 });
    await assert.rejects(session.call("sys.version"), RpcTimeoutError);
    const next = session.call("device.status");
    await tick();
    t.reply(JSON.stringify({ id: t.lastRequest().id, result: {} }));
    assert.deepEqual(await next, {});
});
