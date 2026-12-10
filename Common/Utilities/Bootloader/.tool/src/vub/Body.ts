// The little-endian body codec of the VUB requests. A body is its fields in order: integers little-endian at their fixed width, an array of
// bytes as its bytes, and an optional field last. A body with a tail ends in the bytes that are left, so a tail has no length prefix. The C++
// side is Protocols/VUB/Requests/Body.h (EncodeBody, DecodeBody and the Tail, Body.h:174, 126 and 481), and the bootloader's bodies are in
// Common/Utilities/Bootloader/Vub/Commands.h (the BodyOf layouts, which the TypeScript client mirrors in the next step).
//
// A required field that finds too few bytes is invalidData (DecodeBody, Body.h:126). A reader that runs past the end throws that, and a
// writer refuses a value that does not fit its field, so a body is never written short.


import { VbootError } from "../util/Errors.ts";


const byteRange: number = 0xFF;
const uint16Range: number = 0xFFFF;
const uint32Range: number = 0xFFFFFFFF;
const uint64Range: bigint = 0xFFFFFFFFFFFFFFFFn;


export class BodyWriter {
    private readonly parts: number[] = [];


    // An unsigned integer of one byte.
    public u8(value: number): BodyWriter {
        checkInteger(value, byteRange);
        this.parts.push(value);
        return this;
    }


    // An unsigned integer of two bytes, low byte first.
    public u16(value: number): BodyWriter {
        checkInteger(value, uint16Range);
        this.parts.push(value & 0xFF, (value >>> 8) & 0xFF);
        return this;
    }


    // An unsigned integer of four bytes, low byte first.
    public u32(value: number): BodyWriter {
        checkInteger(value, uint32Range);
        this.parts.push(value & 0xFF, (value >>> 8) & 0xFF, (value >>> 16) & 0xFF, (value >>> 24) & 0xFF);
        return this;
    }


    // An unsigned integer of eight bytes, low byte first.
    public u64(value: bigint): BodyWriter {
        if (value < 0n || value > uint64Range) {
            throw new VbootError(`value ${value} does not fit in an unsigned 64-bit field`);
        }

        for (let shift: number = 0; shift < 64; shift += 8) {
            this.parts.push(Number((value >> BigInt(shift)) & 0xFFn));
        }

        return this;
    }


    // The bytes of an array field, or of a tail, in order.
    public bytes(value: Uint8Array): BodyWriter {
        for (const byte of value) {
            this.parts.push(byte);
        }

        return this;
    }


    public finish(): Uint8Array {
        return Uint8Array.from(this.parts);
    }
}


export class BodyReader {
    private readonly bytes: Uint8Array;

    private position: number = 0;


    constructor(bytes: Uint8Array) {
        this.bytes = bytes;
    }


    // The bytes that are left. An optional field that finds none keeps its default.
    public get remaining(): number {
        return this.bytes.length - this.position;
    }


    public get hasMore(): boolean {
        return this.remaining > 0;
    }


    public u8(): number {
        return this.take(1)[0] ?? 0;
    }


    public u16(): number {
        const bytes: Uint8Array = this.take(2);
        return (bytes[0] ?? 0) | ((bytes[1] ?? 0) << 8);
    }


    public u32(): number {
        const bytes: Uint8Array = this.take(4);
        return ((bytes[0] ?? 0) | ((bytes[1] ?? 0) << 8) | ((bytes[2] ?? 0) << 16)) + (bytes[3] ?? 0) * 0x1000000;
    }


    public u64(): bigint {
        const bytes: Uint8Array = this.take(8);
        let value: bigint = 0n;

        for (let index: number = 7; index >= 0; index--) {
            value = (value << 8n) | BigInt(bytes[index] ?? 0);
        }

        return value;
    }


    // The next count bytes, without a copy.
    public take(count: number): Uint8Array {
        if (count > this.remaining) {
            throw new VbootError(`invalidData: a field of ${count} bytes finds ${this.remaining} bytes left in the body`);
        }

        const slice: Uint8Array = this.bytes.subarray(this.position, this.position + count);
        this.position += count;
        return slice;
    }


    // The bytes that are left, as the tail of the body.
    public rest(): Uint8Array {
        return this.take(this.remaining);
    }
}


function checkInteger(value: number, maximum: number): void {
    if (!Number.isInteger(value) || value < 0 || value > maximum) {
        throw new VbootError(`value ${value} does not fit in an unsigned field of ${maximum}`);
    }
}
