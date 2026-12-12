// HID report framing used by Work Louder devices on their vendor interface.
//
// Every report is 64 bytes: report id, channel, payload length, then the payload.
// A message longer than one payload is carried by consecutive reports.

export const REPORT_SIZE = 64;
export const REPORT_ID = 0x06;
export const HEADER_SIZE = 3;
export const MAX_PAYLOAD = REPORT_SIZE - HEADER_SIZE;

export const Channel = { debug: 1, rpc: 2 } as const;

/** Splits a message into ready-to-write HID reports. An empty message needs none. */
export function encodeReports(message: string | Uint8Array, channel: number = Channel.rpc): Uint8Array[] {
    const bytes = typeof message === "string" ? new TextEncoder().encode(message) : message;
    const reports: Uint8Array[] = [];
    for (let at = 0; at < bytes.length; at += MAX_PAYLOAD) {
        const piece = bytes.subarray(at, at + MAX_PAYLOAD);
        const report = new Uint8Array(REPORT_SIZE);
        report[0] = REPORT_ID;
        report[1] = channel;
        report[2] = piece.length;
        report.set(piece, HEADER_SIZE);
        reports.push(report);
    }
    return reports;
}

export interface DecodedReport {
    channel: number;
    payload: Uint8Array;
}

/** Reads one incoming report. Returns null for anything that is not a well-formed vendor report. */
export function decodeReport(report: Uint8Array): DecodedReport | null {
    if (report.length < HEADER_SIZE || report[0] !== REPORT_ID) {
        return null;
    }
    const length = report[2];
    if (length > MAX_PAYLOAD || HEADER_SIZE + length > report.length) {
        return null;
    }
    return { channel: report[1], payload: report.subarray(HEADER_SIZE, HEADER_SIZE + length) };
}
