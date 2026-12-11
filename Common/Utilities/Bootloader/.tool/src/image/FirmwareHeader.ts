import { writeU32 } from "../util/Bytes.ts";


// The firmware header of an image (ImageCore.h, FirmwareHeader): the CRC-32 and the size of the plaintext application, as two
// little-endian u32 values, eight bytes.
const firmwareHeaderSize: number = 8;


export function encodeFirmwareHeader(crc: number, size: number): Uint8Array {
    const header: Uint8Array = new Uint8Array(firmwareHeaderSize);
    writeU32(header, 0, crc);
    writeU32(header, 4, size);
    return header;
}
