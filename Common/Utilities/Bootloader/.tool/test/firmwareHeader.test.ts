import assert from "node:assert/strict";
import { describe, it } from "node:test";

import { encodeFirmwareHeader } from "../src/image/FirmwareHeader.ts";


describe("encodeFirmwareHeader", (): void => {
    it("writes crc32 and size as little-endian u32 values", (): void => {
        assert.deepEqual(
            Array.from(encodeFirmwareHeader(0xCBF43926, 0x00001234)),
            [0x26, 0x39, 0xF4, 0xCB, 0x34, 0x12, 0x00, 0x00]
        );
    });
});
