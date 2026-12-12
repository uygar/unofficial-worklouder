import assert from "node:assert/strict";
import { test } from "node:test";

import { JsonStream, toWireJson } from "../src/wire-json.ts";

test("toWireJson emits pure ASCII and round-trips", () => {
    const value = { method: "device.name", params: { name: "Müzik 🎹" }, id: 7 };
    const wire = toWireJson(value);
    assert.ok(/^[\x20-\x7e]*$/.test(wire), "only printable ASCII on the wire");
    assert.ok(wire.includes("M\\u00fczik"));
    assert.deepEqual(JSON.parse(wire), value);
});

test("JsonStream skips leading noise and yields each complete object", () => {
    const stream = new JsonStream();
    const out = stream.push('boot log line\n{"id":1,"result":"0.7.0"}{"method":"kb.pl","params":{"p":0,"l":1}}');
    assert.deepEqual(out, [{ id: 1, result: "0.7.0" }, { method: "kb.pl", params: { p: 0, l: 1 } }]);
});

test("JsonStream waits for the rest of an object split across chunks", () => {
    const stream = new JsonStream();
    assert.deepEqual(stream.push('{"id":2,"res'), []);
    assert.deepEqual(stream.push('ult":{"tx":'), []);
    assert.deepEqual(stream.push("5}}"), [{ id: 2, result: { tx: 5 } }]);
});

test("braces and quotes inside strings do not end an object early", () => {
    const stream = new JsonStream();
    const out = stream.push('{"id":3,"result":"a } \\" { b"}');
    assert.deepEqual(out, [{ id: 3, result: 'a } " { b' }]);
});

test("an object that never parses is dropped and the stream recovers", () => {
    const stream = new JsonStream();
    assert.deepEqual(stream.push('{"id":4,"result":oops}{"id":5,"result":true}'), [{ id: 5, result: true }]);
});
