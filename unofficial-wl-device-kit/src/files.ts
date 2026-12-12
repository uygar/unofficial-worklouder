// File transfer sizing. The device accepts at most 4096 base64 characters per chunk,
// which is 3072 raw bytes.

export const CHUNK_BYTES = 3072;

export interface Chunk {
    /** Byte offset of this chunk within the file. */
    offset: number;
    base64: string;
    /** True for the chunk that completes the file. */
    last: boolean;
}

/** Cuts data into transfer chunks. Empty data still yields one, final, chunk. */
export function planChunks(data: Uint8Array): Chunk[] {
    const chunks: Chunk[] = [];
    for (let offset = 0; offset < data.length || chunks.length === 0; offset += CHUNK_BYTES) {
        const piece = data.subarray(offset, offset + CHUNK_BYTES);
        chunks.push({
            offset,
            base64: Buffer.from(piece.buffer, piece.byteOffset, piece.byteLength).toString("base64"),
            last: offset + CHUNK_BYTES >= data.length,
        });
    }
    return chunks;
}
