// JSON as it travels to and from the device.

/** Serialises a value as JSON using only printable ASCII; other characters become \uXXXX. */
export function toWireJson(value: unknown): string {
    return JSON.stringify(value).replace(/[^\x20-\x7e]/g, (unit) =>
        "\\u" + unit.charCodeAt(0).toString(16).padStart(4, "0"));
}

const MAX_BUFFERED = 4 * 1024 * 1024;

/**
 * Turns a stream of text fragments into complete JSON objects.
 *
 * The device interleaves log text with replies and splits replies across reports, so
 * the stream skips anything before an opening brace and waits until the matching
 * closing brace has arrived. An object that is balanced but does not parse is dropped.
 */
export class JsonStream {
    private buffer = "";

    push(text: string): unknown[] {
        this.buffer += text;
        const complete: unknown[] = [];
        for (;;) {
            const start = this.buffer.indexOf("{");
            if (start < 0) {
                this.buffer = "";
                break;
            }
            const end = closingBrace(this.buffer, start);
            if (end < 0) {
                this.buffer = this.buffer.length - start > MAX_BUFFERED ? "" : this.buffer.slice(start);
                break;
            }
            const candidate = this.buffer.slice(start, end + 1);
            this.buffer = this.buffer.slice(end + 1);
            try {
                complete.push(JSON.parse(candidate));
            } catch {
                // not JSON after all; carry on with what follows
            }
        }
        return complete;
    }
}

/** Index of the brace that closes the object opened at `start`, or -1 if it has not arrived. */
function closingBrace(text: string, start: number): number {
    let depth = 0;
    let inString = false;
    for (let i = start; i < text.length; i++) {
        const ch = text[i];
        if (inString) {
            if (ch === "\\") {
                i++;
            } else if (ch === '"') {
                inString = false;
            }
        } else if (ch === '"') {
            inString = true;
        } else if (ch === "{") {
            depth++;
        } else if (ch === "}" && --depth === 0) {
            return i;
        }
    }
    return -1;
}
