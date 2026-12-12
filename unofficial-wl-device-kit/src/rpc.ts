// Request/response exchange with a device.
//
// A request is {method, params, id}; the reply repeats the id (as "id" or "i") and
// carries either "result" or "error". Anything else that arrives with a "method" is
// a notification the device sent on its own.

import type { Transport } from "./transport.ts";
import { JsonStream, toWireJson } from "./wire-json.ts";

export const DEFAULT_TIMEOUT_MS = 10_000;

/** The device answered with an error object. */
export class RpcError extends Error {
    readonly code: number;
    readonly data: unknown;

    constructor(code: number, message: string, data?: unknown) {
        super(message);
        this.name = "RpcError";
        this.code = code;
        this.data = data;
    }
}

/** No reply arrived in time. */
export class RpcTimeoutError extends Error {
    constructor(method: string, timeoutMs: number) {
        super(`no reply to ${method} within ${timeoutMs} ms`);
        this.name = "RpcTimeoutError";
    }
}

export interface RpcOptions {
    timeoutMs?: number;
}

export type NotificationHandler = (method: string, params: unknown) => void;

interface Pending {
    id: number;
    finish(outcome: () => void): void;
    resolve(value: unknown): void;
    reject(reason: unknown): void;
}

export class RpcSession {
    private readonly transport: Transport;
    private readonly timeoutMs: number;
    private readonly stream = new JsonStream();
    private nextId = 1;
    private pending: Pending | undefined;
    private tail: Promise<unknown> = Promise.resolve();
    private notify: NotificationHandler = () => {};

    constructor(transport: Transport, options: RpcOptions = {}) {
        this.transport = transport;
        this.timeoutMs = options.timeoutMs ?? DEFAULT_TIMEOUT_MS;
        transport.onText((text) => this.receive(text));
    }

    /** Sends a request once every earlier one has settled, and resolves with its result. */
    call(method: string, params: unknown = null, options: RpcOptions = {}): Promise<unknown> {
        const run = () => this.exchange(method, params ?? null, options.timeoutMs ?? this.timeoutMs);
        const outcome = this.tail.then(run, run);
        this.tail = outcome.catch(() => {});
        return outcome;
    }

    onNotification(handler: NotificationHandler): void {
        this.notify = handler;
    }

    close(): Promise<void> {
        return this.transport.close();
    }

    private exchange(method: string, params: unknown, timeoutMs: number): Promise<unknown> {
        const id = this.nextId++;
        return new Promise((resolve, reject) => {
            const timer = setTimeout(() => {
                if (this.pending?.id === id) {
                    this.pending = undefined;
                    reject(new RpcTimeoutError(method, timeoutMs));
                }
            }, timeoutMs);
            const finish = (outcome: () => void) => {
                clearTimeout(timer);
                this.pending = undefined;
                outcome();
            };
            this.pending = { id, finish, resolve, reject };
            this.transport.send(toWireJson({ method, params, id })).catch((err) => {
                if (this.pending?.id === id) {
                    finish(() => reject(err));
                }
            });
        });
    }

    private receive(text: string): void {
        for (const message of this.stream.push(text)) {
            if (message !== null && typeof message === "object") {
                this.dispatch(message as Record<string, unknown>);
            }
        }
    }

    private dispatch(message: Record<string, unknown>): void {
        const id = message.id ?? message.i;
        const pending = this.pending;
        const isReply = "result" in message || "error" in message;
        if (pending && isReply && id !== undefined && Number(id) === pending.id) {
            const error = message.error as { code?: unknown; message?: unknown; data?: unknown } | null | undefined;
            if (error && typeof error === "object") {
                const code = typeof error.code === "number" ? error.code : 0;
                const text = typeof error.message === "string" ? error.message : "device reported an error";
                pending.finish(() => pending.reject(new RpcError(code, text, error.data)));
            } else {
                pending.finish(() => pending.resolve(message.result));
            }
        } else if (typeof message.method === "string") {
            this.notify(message.method, message.params);
        }
    }
}
