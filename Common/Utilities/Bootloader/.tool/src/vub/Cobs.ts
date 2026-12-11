// COBS framing of the VUB stack (Cheshire and Baker), as the C++ framing has it: Protocols/VUB/Framing/Cobs.h, on the shared codec
// Utilities/Encoding/COBS/Cobs.h. A frame is the encoded packet and a zero delimiter. The packet holds no zero, so a zero ends a frame.
// The framing has no check of its own: the CRC of the transform (crc16.ts) does that.


const delimiter: number = 0x00;
const maxBlock: number = 0xFF;


// Encodes one packet as a frame, delimiter included. An empty packet is refused, as the C++ framing refuses it.
export function cobsEncode(packet: Uint8Array): Uint8Array {
    if (packet.length === 0) {
        throw new Error("cobs: an empty packet is not framed");
    }

    const output: number[] = [];
    let codePosition: number = 0;
    let code: number = 1;
    output.push(0);

    for (const byte of packet) {
        if (byte === 0x00) {
            output[codePosition] = code;
            codePosition = output.length;
            output.push(0);
            code = 1;
        } else {
            output.push(byte);
            code++;

            if (code === maxBlock) {
                output[codePosition] = code;
                codePosition = output.length;
                output.push(0);
                code = 1;
            }
        }
    }

    output[codePosition] = code;
    output.push(delimiter);
    return Uint8Array.from(output);
}


// Decodes one frame, given without its delimiter, into its packet. A zero inside the frame, or a block that runs past its end, breaks the
// frame: the C++ decoder reports it as broken.
export function cobsDecode(frame: Uint8Array): Uint8Array {
    const output: number[] = [];
    let position: number = 0;

    while (position < frame.length) {
        const code: number = frame[position] ?? 0x00;

        if (code === 0x00) {
            throw new Error("cobs: a zero inside the frame, the frame is broken");
        }

        if (position + code > frame.length) {
            throw new Error("cobs: a block runs past the end of the frame, the frame is broken");
        }

        for (let index: number = 1; index < code; index++) {
            const byte: number = frame[position + index] ?? 0x00;

            if (byte === 0x00) {
                throw new Error("cobs: a zero inside the frame, the frame is broken");
            }

            output.push(byte);
        }

        if (code !== maxBlock && position + code < frame.length) {
            output.push(0x00);
        }

        position += code;
    }

    if (output.length === 0 && frame.length > 0) {
        throw new Error("cobs: a frame with no data is broken");
    }

    return Uint8Array.from(output);
}
