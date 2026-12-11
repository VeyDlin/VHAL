import assert from "node:assert/strict";
import { describe, it } from "node:test";

import { BodyReader, BodyWriter } from "../src/vub/Body.ts";


describe("body codec: writing", () => {
    it("writes 16 and 32-bit integers little-endian", () => {
        const body: Uint8Array = new BodyWriter()
            .u16(0x0102)
            .u32(0x01020304)
            .finish();

        assert.deepEqual(Array.from(body), [0x02, 0x01, 0x04, 0x03, 0x02, 0x01]);
    });


    it("writes a 64-bit integer little-endian", () => {
        const body: Uint8Array = new BodyWriter().u64(0x0102030405060708n).finish();

        assert.deepEqual(Array.from(body), [0x08, 0x07, 0x06, 0x05, 0x04, 0x03, 0x02, 0x01]);
    });


    it("writes the bytes of an array field in order, and a tail after the fixed fields", () => {
        const body: Uint8Array = new BodyWriter()
            .u8(0x01)
            .bytes(Uint8Array.from([0xAA, 0xBB]))
            .finish();

        assert.deepEqual(Array.from(body), [0x01, 0xAA, 0xBB]);
    });


    it("refuses a value that does not fit its field", () => {
        assert.throws(() => new BodyWriter().u8(256), /does not fit/);
        assert.throws(() => new BodyWriter().u8(-1), /does not fit/);
        assert.throws(() => new BodyWriter().u8(1.5), /does not fit/);
        assert.throws(() => new BodyWriter().u16(0x10000), /does not fit/);
        assert.throws(() => new BodyWriter().u32(0x100000000), /does not fit/);
        assert.throws(() => new BodyWriter().u64(-1n), /does not fit/);
    });
});


describe("body codec: reading", () => {
    it("reads the fields in order, little-endian", () => {
        const reader: BodyReader = new BodyReader(Uint8Array.from([0x02, 0x01, 0x04, 0x03, 0x02, 0x01, 0xFF]));

        assert.equal(reader.u16(), 0x0102);
        assert.equal(reader.u32(), 0x01020304);
        assert.equal(reader.remaining, 1);
    });


    it("reads a 64-bit integer as a bigint", () => {
        const reader: BodyReader = new BodyReader(Uint8Array.from([0x08, 0x07, 0x06, 0x05, 0x04, 0x03, 0x02, 0x01]));

        assert.equal(reader.u64(), 0x0102030405060708n);
    });


    it("refuses a required field that finds too few bytes, as invalidData", () => {
        const reader: BodyReader = new BodyReader(Uint8Array.from([0x01, 0x02, 0x03]));

        assert.throws(() => reader.u32(), /invalidData/);
    });


    it("tells an optional field that is not there: hasMore is false at the end", () => {
        const reader: BodyReader = new BodyReader(Uint8Array.from([0x05]));

        assert.equal(reader.hasMore, true);
        assert.equal(reader.u8(), 5);
        assert.equal(reader.hasMore, false);
    });


    it("gives the rest of the body as a tail, and leaves nothing", () => {
        const reader: BodyReader = new BodyReader(Uint8Array.from([0x01, 0x0A, 0x0B, 0x0C]));

        assert.equal(reader.u8(), 1);
        assert.deepEqual(Array.from(reader.rest()), [0x0A, 0x0B, 0x0C]);
        assert.equal(reader.remaining, 0);
    });
});


describe("body codec: the GetInfo reply", () => {
    it("writes and reads the fields of InfoReply in their order, 20 bytes in all", () => {
        const body: Uint8Array = new BodyWriter()
            .u64(0x0000000000000102n)
            .u32(0x08000000)
            .u32(0x00010000)
            .u8(0x02)
            .u8(0x00)
            .u8(0x03)
            .u8(0x06)
            .finish();

        assert.equal(body.length, 20);

        const reader: BodyReader = new BodyReader(body);

        assert.equal(reader.u64(), 0x102n);
        assert.equal(reader.u32(), 0x08000000);
        assert.equal(reader.u32(), 0x00010000);
        assert.equal(reader.u8(), 0x02);
        assert.equal(reader.u8(), 0x00);
        assert.equal(reader.u8(), 0x03);
        assert.equal(reader.u8(), 0x06);
        assert.equal(reader.remaining, 0);
    });
});
