import assert from "node:assert/strict";
import { describe, it } from "node:test";

import {
    codes,
    decodeFinal,
    decodeInterim,
    decodePingReply,
    encodePingRequest,
    encodeRequest,
    kinds,
    RequestNumbers,
    resultOfCode
} from "../src/vub/Requests.ts";


describe("requests wire: packets", () => {
    it("writes a REQUEST as kind 01, the command id, the number (LE), the tag and the body", () => {
        const packet: Uint8Array = encodeRequest(0x14, 0x0102, 0x07, Uint8Array.from([0xAA, 0xBB]));

        assert.deepEqual(Array.from(packet), [0x01, 0x14, 0x02, 0x01, 0x07, 0xAA, 0xBB]);
    });


    it("appends the upload tail after the body of a REQUEST", () => {
        const packet: Uint8Array = encodeRequest(0x11, 0x0001, 0x01, new Uint8Array(0), Uint8Array.from([0x09]));

        assert.deepEqual(Array.from(packet), [0x01, 0x11, 0x01, 0x00, 0x01, 0x09]);
    });


    it("reads a FINAL with code ok: the status byte, then the body", () => {
        const final = decodeFinal(Uint8Array.from([0x03, 0x05, 0x00, 0x09, 0x00, 0x00, 0x11, 0x22]));

        assert.notEqual(final, undefined);
        assert.equal(final?.number, 0x0005);
        assert.equal(final?.tag, 0x09);
        assert.equal(final?.code, codes.ok);
        assert.equal(final?.status, 0x00);
        assert.deepEqual(Array.from(final?.body ?? []), [0x11, 0x22]);
    });


    it("reads a FINAL with an error code: no status and no body", () => {
        const final = decodeFinal(Uint8Array.from([0x03, 0x05, 0x00, 0x09, 0x04]));

        assert.notEqual(final, undefined);
        assert.equal(final?.code, codes.busy);
        assert.equal(final?.status, 0);
        assert.equal(final?.body.length, 0);
    });


    it("refuses a FINAL whose status is in the reserved range 0xF0 to 0xFF as invalidData", () => {
        const final = decodeFinal(Uint8Array.from([0x03, 0x05, 0x00, 0x09, 0x00, 0xF0]));

        assert.notEqual(final, undefined);
        assert.equal(final?.code, codes.invalidData);
    });


    it("returns undefined for a FINAL that is too short for its header, or another kind", () => {
        assert.equal(decodeFinal(Uint8Array.from([0x03, 0x05, 0x00, 0x09, 0x00])), undefined);
        assert.equal(decodeFinal(Uint8Array.from([0x02, 0x05, 0x00, 0x09, 0x00, 0x00])), undefined);
    });


    it("reads an INTERIM: number, tag, index and status", () => {
        const interim = decodeInterim(Uint8Array.from([kinds.interim, 0x05, 0x00, 0x09, 0x03, 0x04]));

        assert.notEqual(interim, undefined);
        assert.equal(interim?.number, 5);
        assert.equal(interim?.tag, 9);
        assert.equal(interim?.index, 3);
        assert.equal(interim?.status, 0x04);
    });


    it("refuses an INTERIM whose status is in the reserved range, other than the cancel refusal", () => {
        assert.equal(decodeInterim(Uint8Array.from([0x02, 0x05, 0x00, 0x09, 0x01, 0xF0])), undefined);
        assert.notEqual(decodeInterim(Uint8Array.from([0x02, 0x05, 0x00, 0x09, 0x01, 0xF8])), undefined);
    });
});


describe("requests wire: refusal codes", () => {
    it("maps the named codes to their results", () => {
        assert.equal(resultOfCode(codes.cancelled), "operationCancelled");
        assert.equal(resultOfCode(codes.notSupported), "notSupported");
        assert.equal(resultOfCode(codes.busy), "busy");
        assert.equal(resultOfCode(codes.timeout), "timeout");
        assert.equal(resultOfCode(codes.invalidParameter), "invalidParameter");
    });


    it("maps the invalid data code and every code version 1 does not name to invalidData", () => {
        assert.equal(resultOfCode(codes.invalidData), "invalidData");
        assert.equal(resultOfCode(codes.dataChanged), "invalidData");
        assert.equal(resultOfCode(8), "invalidData");
        assert.equal(resultOfCode(255), "invalidData");
    });
});


describe("requests wire: numbers and tags", () => {
    it("starts at number 1 and tag 1, as the requester does without a session", () => {
        const numbers: RequestNumbers = new RequestNumbers();
        const first = numbers.take(() => false);

        assert.deepEqual(first, { number: 1, tag: 1 });
    });


    it("advances the number and the tag together", () => {
        const numbers: RequestNumbers = new RequestNumbers();
        numbers.take(() => false);

        assert.deepEqual(numbers.take(() => false), { number: 2, tag: 2 });
    });


    it("wraps the tag at 256 and carries the number on", () => {
        const numbers: RequestNumbers = new RequestNumbers();

        for (let index: number = 1; index < 255; index++) {
            numbers.take(() => false);
        }

        assert.deepEqual(numbers.take(() => false), { number: 255, tag: 255 });
        assert.deepEqual(numbers.take(() => false), { number: 256, tag: 0 });
    });


    it("wraps the number from 0xFFFF to 1, never sending 0", () => {
        const numbers: RequestNumbers = new RequestNumbers();

        for (let index: number = 1; index < 0xFFFF; index++) {
            numbers.take(() => false);
        }

        assert.deepEqual(numbers.take(() => false).number, 0xFFFF);
        assert.deepEqual(numbers.take(() => false).number, 1);
    });


    it("skips a number that an open request still has", () => {
        const numbers: RequestNumbers = new RequestNumbers();

        assert.deepEqual(numbers.take((candidate: number): boolean => candidate === 1), { number: 2, tag: 1 });
    });
});


describe("requests wire: built-in ping", () => {
    it("writes a ping as kind 01, id F0, the number, the tag, the stamp (LE) and the padding", () => {
        const packet: Uint8Array = encodePingRequest(0x0003, 0x04, 0x01020304, 3);

        assert.deepEqual(Array.from(packet), [0x01, 0xF0, 0x03, 0x00, 0x04, 0x04, 0x03, 0x02, 0x01, 0x00, 0x01, 0x02]);
    });


    it("reads the stamp and the padding of a ping reply, which is a FINAL with code ok", () => {
        const reply = decodePingReply(Uint8Array.from([0x03, 0x03, 0x00, 0x04, 0x00, 0x00, 0x04, 0x03, 0x02, 0x01, 0x00, 0x01, 0x02]));

        assert.notEqual(reply, undefined);
        assert.equal(reply?.stamp, 0x01020304);
        assert.deepEqual(Array.from(reply?.padding ?? []), [0x00, 0x01, 0x02]);
    });


    it("refuses a ping reply with a status, or with no stamp", () => {
        assert.equal(decodePingReply(Uint8Array.from([0x03, 0x03, 0x00, 0x04, 0x00, 0x01, 0x04, 0x03, 0x02, 0x01])), undefined);
        assert.equal(decodePingReply(Uint8Array.from([0x03, 0x03, 0x00, 0x04, 0x00, 0x00, 0x04, 0x03])), undefined);
    });
});
