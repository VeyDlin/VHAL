import assert from "node:assert/strict";
import { describe, it } from "node:test";

import { Status, statusName } from "../src/protocol/Status.ts";


describe("reply status", (): void => {
    it("keeps the status values of ImageCore.h", (): void => {
        assert.equal(Status.Success, 0x00);
        assert.equal(Status.Error, 0x01);
        assert.equal(Status.InvalidCommand, 0x02);
        assert.equal(Status.InvalidParameters, 0x03);
        assert.equal(Status.Busy, 0x04);
        assert.equal(Status.NotReady, 0x05);
        assert.equal(Status.Protected, 0x06);
        assert.equal(Status.CryptoError, 0x07);
        assert.equal(Status.AccessDenied, 0x08);
        assert.equal(Status.EndOfData, 0x09);
        assert.equal(Status.ChecksumMismatch, 0x0A);
    });

    it("gives the name of a known status, and a hex name for an unknown code", (): void => {
        assert.equal(statusName(Status.ChecksumMismatch), "ChecksumMismatch");
        assert.equal(statusName(Status.Success), "Success");
        assert.equal(statusName(0xEE), "Unknown(0xee)");
    });
});
