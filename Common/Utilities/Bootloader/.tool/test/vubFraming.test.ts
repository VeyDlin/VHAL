import assert from "node:assert/strict";
import { describe, it } from "node:test";

import { cobsDecode, cobsEncode } from "../src/vub/Cobs.ts";
import { crc16Modbus, crc16ModbusBytes } from "../src/vub/Crc16.ts";


function bytesOf(values: number[]): Uint8Array {
    return Uint8Array.from(values);
}


describe("VUB COBS framing", () => {
    // The vectors of the Cheshire and Baker paper, each followed by the frame delimiter. The C++ codec is Utilities/Encoding/COBS/Cobs.h.
    const vectors: { name: string; plain: number[]; encoded: number[] }[] = [
        { name: "one zero", plain: [0x00], encoded: [0x01, 0x01] },
        { name: "two zeros", plain: [0x00, 0x00], encoded: [0x01, 0x01, 0x01] },
        { name: "zero between data", plain: [0x00, 0x11, 0x00], encoded: [0x01, 0x02, 0x11, 0x01] },
        { name: "zero in the middle", plain: [0x11, 0x22, 0x00, 0x33], encoded: [0x03, 0x11, 0x22, 0x02, 0x33] },
        { name: "no zero", plain: [0x11, 0x22, 0x33, 0x44], encoded: [0x05, 0x11, 0x22, 0x33, 0x44] },
        { name: "zeros at the end", plain: [0x11, 0x00, 0x00, 0x00], encoded: [0x02, 0x11, 0x01, 0x01, 0x01] }
    ];

    for (const vector of vectors) {
        it(`encodes ${vector.name} and appends the delimiter`, () => {
            const frame: Uint8Array = cobsEncode(bytesOf(vector.plain));
            assert.deepEqual(frame, bytesOf([...vector.encoded, 0x00]));
        });

        it(`decodes ${vector.name} from the frame without its delimiter`, () => {
            const plain: Uint8Array = cobsDecode(bytesOf(vector.encoded));
            assert.deepEqual(plain, bytesOf(vector.plain));
        });
    }

    it("codes 254 non-zero bytes as one full block and an empty final block", () => {
        const plain: number[] = [];

        for (let value: number = 1; value <= 254; value++) {
            plain.push(value);
        }

        const frame: Uint8Array = cobsEncode(bytesOf(plain));
        assert.equal(frame[0], 0xFF);
        assert.equal(frame[255], 0x01);
        assert.equal(frame[256], 0x00);
        assert.equal(frame.length, 257);
        assert.deepEqual(cobsDecode(frame.subarray(0, 256)), bytesOf(plain));
    });

    it("round-trips every length from 1 to 600 with zeros in the data", () => {
        for (let length: number = 1; length <= 600; length++) {
            const plain: Uint8Array = new Uint8Array(length);

            for (let index: number = 0; index < length; index++) {
                plain[index] = (index * 37 + length) % 4 === 0 ? 0x00 : (index * 91 + 7) & 0xFF;
            }

            const frame: Uint8Array = cobsEncode(plain);
            assert.equal(frame[frame.length - 1], 0x00, `delimiter of length ${length}`);
            assert.ok(!frame.subarray(0, frame.length - 1).includes(0x00), `no zero inside the frame of length ${length}`);
            assert.deepEqual(cobsDecode(frame.subarray(0, frame.length - 1)), plain);
        }
    });

    it("refuses an empty packet on encode, as the C++ framing does", () => {
        assert.throws(() => cobsEncode(new Uint8Array(0)), /empty/);
    });

    it("refuses a block that runs past the end of the frame", () => {
        assert.throws(() => cobsDecode(bytesOf([0x05, 0x11])), /broken/);
    });

    it("refuses a zero inside the frame body", () => {
        assert.throws(() => cobsDecode(bytesOf([0x02, 0x00])), /broken/);
    });
});


describe("VUB CRC-16/MODBUS", () => {
    it("gives the check value of the standard for 123456789", () => {
        const text: Uint8Array = new TextEncoder().encode("123456789");
        assert.equal(crc16Modbus(text), 0x4B37);
    });

    it("writes the CRC low byte first, as the C++ transform does", () => {
        const text: Uint8Array = new TextEncoder().encode("123456789");
        assert.deepEqual(crc16ModbusBytes(text), bytesOf([0x37, 0x4B]));
    });

    it("gives the initial value 0xFFFF for no data", () => {
        assert.equal(crc16Modbus(new Uint8Array(0)), 0xFFFF);
    });
});
