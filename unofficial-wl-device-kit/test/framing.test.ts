import assert from "node:assert/strict";
import { test } from "node:test";

import { Channel, MAX_PAYLOAD, REPORT_SIZE, decodeReport, encodeReports } from "../src/framing.ts";

const text = (bytes: Uint8Array) => new TextDecoder().decode(bytes);

test("a short message becomes one 64-byte report with id, channel and length", () => {
    const reports = encodeReports("hello");
    assert.equal(reports.length, 1);
    const r = reports[0];
    assert.equal(r.length, REPORT_SIZE);
    assert.deepEqual([...r.subarray(0, 3)], [0x06, Channel.rpc, 5]);
    assert.equal(text(r.subarray(3, 8)), "hello");
    assert.ok(r.subarray(8).every((b) => b === 0), "rest of the report is zero padding");
});

test("a long message is split into 61-byte payloads in order", () => {
    const message = "x".repeat(150);
    const reports = encodeReports(message);
    assert.deepEqual(reports.map((r) => r[2]), [61, 61, 28]);
    const joined = reports.map((r) => text(r.subarray(3, 3 + r[2]))).join("");
    assert.equal(joined, message);
});

test("length counts UTF-8 bytes, not characters", () => {
    const reports = encodeReports("é".repeat(40)); // 80 bytes
    assert.deepEqual(reports.map((r) => r[2]), [61, 19]);
});

test("an exact multiple of the payload size produces no empty trailing report", () => {
    assert.equal(encodeReports("y".repeat(MAX_PAYLOAD * 2)).length, 2);
    assert.equal(encodeReports("").length, 0);
});

test("the channel byte is caller-selectable", () => {
    assert.equal(encodeReports("log", Channel.debug)[0][1], 1);
});

test("decodeReport returns channel and payload, and rejects malformed reports", () => {
    const [report] = encodeReports("ping");
    const decoded = decodeReport(report);
    assert.ok(decoded);
    assert.equal(decoded.channel, Channel.rpc);
    assert.equal(text(decoded.payload), "ping");

    const wrongId = Uint8Array.from(report);
    wrongId[0] = 0x01;
    assert.equal(decodeReport(wrongId), null);

    const tooLong = Uint8Array.from(report);
    tooLong[2] = MAX_PAYLOAD + 1;
    assert.equal(decodeReport(tooLong), null);

    assert.equal(decodeReport(new Uint8Array(2)), null);
});
