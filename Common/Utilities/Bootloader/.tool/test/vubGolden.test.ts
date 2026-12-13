import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import path from "node:path";
import { describe, it } from "node:test";

import { encodeFrame } from "../src/vub/Chain.ts";
import { cobsDecode } from "../src/vub/Cobs.ts";
import { crc16ModbusBytes } from "../src/vub/Crc16.ts";
import { decodeFinal, decodeInterim, decodeRequest, encodeRequest, kinds } from "../src/vub/Requests.ts";
import { encodeAcknowledgement, encodeSequenced } from "../src/vub/Reliable.ts";
import { bootloaderTransfer, decodeAsk, decodePart, decodeStart, encodeAsk, encodeEnd, encodeUploadPart, partWidthOf } from "../src/vub/Transfer.ts";
import { fromHex, toHex } from "../src/util/Hex.ts";


// The golden vectors are written by the C++ stack (npm run vectors:build) for a fixed script: the frames it sent and received, each with its
// decoded fields. The TypeScript side decodes every frame to those fields and re-encodes the host's frames byte for byte. The start number
// of the host's Reliable is 0x1234, which the C++ requester uses for this script (the vector program sets it).
const startSequence: number = 0x1234;
const width: number = partWidthOf(bootloaderTransfer);
const vectorsPath: string = path.join(import.meta.dirname, "vectors", "bootloader.json");


interface RecordRequests {
    kind: string;
    first?: string;
    id?: string;
    number?: number;
    tag?: string;
    body?: string;
    index?: string;
    status?: string;
    code?: string;
}


interface RecordReliable {
    flags: string;
    sequence?: number;
    delta?: number;
    ack_number?: number;
}


interface GoldenRecord {
    index: number;
    direction: "host-to-device" | "device-to-host";
    frame: string;
    crc: string;
    payload: string;
    reliable: RecordReliable;
    requests: RecordRequests | null;
}


interface GoldenFile {
    schema: string;
    script: string;
    scriptCompleted: boolean;
    records: GoldenRecord[];
}


interface Header {
    flags: number;
    sequence: number | undefined;
    delta: number | undefined;
    acknowledgement: number | undefined;
    rest: Uint8Array;
}


const file: GoldenFile = JSON.parse(readFileSync(vectorsPath, "utf8"));


function byteHex(value: number): string {
    return "0x" + value.toString(16).padStart(2, "0");
}


function readLe(bytes: Uint8Array, at: number): number {
    return (bytes[at] ?? 0) | ((bytes[at + 1] ?? 0) << 8);
}


// The packet of a frame, with its CRC checked: the frame is the packet, its CRC-16 low byte first, and COBS, with a zero delimiter.
function packetOf(frame: Uint8Array): Uint8Array {
    assert.equal(frame[frame.length - 1], 0x00, "a frame ends with its delimiter");
    const decoded: Uint8Array = cobsDecode(frame.subarray(0, frame.length - 1));
    const payload: Uint8Array = decoded.subarray(0, decoded.length - 2);
    const check: Uint8Array = crc16ModbusBytes(payload);
    assert.equal(check[0], decoded[decoded.length - 2], "the CRC low byte matches");
    assert.equal(check[1], decoded[decoded.length - 1], "the CRC high byte matches");
    return payload;
}


// The Reliable header of the sessionless stack: flags, then the sequence and the delta when sequenced, then the acknowledgement when it
// acknowledges. The rest is the requests layer's packet.
function headerOf(packet: Uint8Array): Header {
    const flags: number = packet[0] ?? 0;
    let at: number = 1;
    let sequence: number | undefined = undefined;
    let delta: number | undefined = undefined;
    let acknowledgement: number | undefined = undefined;

    if ((flags & 0x01) !== 0) {
        sequence = readLe(packet, at);
        delta = packet[at + 2] ?? 0;
        at += 3;
    }

    if ((flags & 0x02) !== 0) {
        acknowledgement = readLe(packet, at);
        at += 2;
    }

    return { flags, sequence, delta, acknowledgement, rest: packet.subarray(at) };
}


// The requests packet of a record, decoded to the fields of its record. A kind that the golden file leaves unnamed is checked by its first
// byte and decoded by the transfer codec where it has one.
function checkRequests(rest: Uint8Array, record: GoldenRecord): void {
    const expected: RecordRequests | null = record.requests;

    if (expected === null) {
        assert.equal(rest.length, 0, "an acknowledgement carries no requests packet");
        return;
    }

    if (expected.kind === "REQUEST") {
        const request = decodeRequest(rest);
        assert.notEqual(request, undefined);
        assert.equal(byteHex(request?.id ?? -1), expected.id);
        assert.equal(request?.number, expected.number);
        assert.equal(byteHex(request?.tag ?? -1), expected.tag);
        assert.equal(toHex(request?.body ?? new Uint8Array(0)), expected.body);
        return;
    }

    if (expected.kind === "INTERIM") {
        const interim = decodeInterim(rest);
        assert.notEqual(interim, undefined);
        assert.equal(interim?.number, expected.number);
        assert.equal(byteHex(interim?.tag ?? -1), expected.tag);
        assert.equal(byteHex(interim?.index ?? -1), expected.index);
        assert.equal(byteHex(interim?.status ?? -1), expected.status);
        return;
    }

    if (expected.kind === "FINAL") {
        const final = decodeFinal(rest);
        assert.notEqual(final, undefined);
        assert.equal(final?.number, expected.number);
        assert.equal(byteHex(final?.tag ?? -1), expected.tag);
        assert.equal(byteHex(final?.code ?? -1), expected.code);
        assert.equal(byteHex(final?.status ?? 0), expected.status ?? "0x00");
        assert.equal(toHex(final?.body ?? new Uint8Array(0)), expected.body ?? "");
        return;
    }

    assert.equal(byteHex(rest[0] ?? -1), expected.first, "the kind byte of an unnamed kind is recorded");
    assert.notEqual(decodeKnown(rest), undefined, "an unnamed kind decodes with the transfer codec");
}


// Decodes a packet of the transfer kinds that the golden file does not name: a START, an ASK, a PART, or an END.
function decodeKnown(rest: Uint8Array): unknown {
    const kind: number = rest[0] ?? 0;

    if (kind === kinds.start) {
        return decodeStart(rest);
    }

    if (kind === kinds.ask || kind === kinds.uploadAsk) {
        return decodeAsk(rest, width);
    }

    if (kind === kinds.part) {
        return decodePart(rest, width);
    }

    if (kind === kinds.end) {
        return { number: readLe(rest, 1), tag: rest[3] ?? 0, code: rest[4] ?? 0 };
    }

    if (kind === kinds.uploadPart) {
        return { number: readLe(rest, 1), tag: rest[3] ?? 0, index: readLe(rest, 4), bytes: rest.subarray(4 + width) };
    }

    return undefined;
}


// Re-encodes the requests packet of a host record from its decoded fields. The kinds that carry no record fields are decoded first.
function reencodeRequests(rest: Uint8Array): Uint8Array {
    const kind: number = rest[0] ?? 0;

    if (kind === kinds.request) {
        const request = decodeRequest(rest);
        assert.notEqual(request, undefined);
        return encodeRequest(request?.id ?? 0, request?.number ?? 0, request?.tag ?? 0, request?.body ?? new Uint8Array(0));
    }

    if (kind === kinds.ask || kind === kinds.uploadAsk) {
        const ask = decodeAsk(rest, width);
        assert.notEqual(ask, undefined);
        return encodeAsk(kind, ask?.number ?? 0, ask?.tag ?? 0, ask?.flags ?? 0, ask?.dataTag ?? 0, ask?.ranges ?? [], width);
    }

    if (kind === kinds.end) {
        const fields = decodeKnown(rest) as { number: number; tag: number; code: number };
        return encodeEnd(fields.number, fields.tag, fields.code);
    }

    if (kind === kinds.uploadPart) {
        const fields = decodeKnown(rest) as { number: number; tag: number; index: number; bytes: Uint8Array };
        return encodeUploadPart(fields.number, fields.tag, fields.index, fields.bytes, width);
    }

    throw new Error(`the golden file has no host record of kind ${byteHex(kind)} to re-encode`);
}


describe("golden vectors of the VUB chain", (): void => {
    it("is the complete script of the C++ stack, numbered in order", (): void => {
        assert.equal(file.schema, "vub-golden-1");
        assert.equal(file.scriptCompleted, true);
        assert.ok(file.records.length > 0);
        file.records.forEach((record: GoldenRecord, position: number): void => {
            assert.equal(record.index, position);
        });
    });

    it("decodes every frame to its recorded payload, with the CRC good", (): void => {
        for (const record of file.records) {
            assert.equal(record.crc, "ok", `record ${record.index}`);
            const frame: Uint8Array = fromHex(record.frame);
            assert.equal(toHex(encodeFrame(packetOf(frame))), record.frame, `record ${record.index} frames back to its bytes`);
            assert.equal(toHex(packetOf(frame)), record.payload, `record ${record.index} payload`);
        }
    });

    it("reads the Reliable header of every packet as recorded", (): void => {
        for (const record of file.records) {
            const header: Header = headerOf(packetOf(fromHex(record.frame)));
            assert.equal(byteHex(header.flags), record.reliable.flags, `record ${record.index} flags`);

            if (record.reliable.sequence !== undefined) {
                assert.equal(header.sequence, record.reliable.sequence, `record ${record.index} sequence`);
                assert.equal(header.delta, record.reliable.delta, `record ${record.index} delta`);
            }

            if (record.reliable.ack_number !== undefined) {
                assert.equal(header.acknowledgement, record.reliable.ack_number, `record ${record.index} acknowledgement`);
            }
        }
    });

    it("decodes the requests of every packet to its recorded fields", (): void => {
        for (const record of file.records) {
            checkRequests(headerOf(packetOf(fromHex(record.frame))).rest, record);
        }
    });

    it("re-encodes every host frame byte for byte from its fields, with the start number 0x1234", (): void => {
        const sequences: number[] = [];

        for (const record of file.records) {
            if (record.direction !== "host-to-device") {
                continue;
            }

            const header: Header = headerOf(packetOf(fromHex(record.frame)));
            let packet: Uint8Array;

            if (header.flags === 0x12) {
                packet = encodeAcknowledgement(header.acknowledgement ?? 0);
            } else if ((header.flags & 0x01) !== 0) {
                const sequence: number = header.sequence ?? 0;

                // A new sequence is the next one after the start; a retransmission repeats an earlier one
                if (sequences.length === 0) {
                    assert.equal(sequence, startSequence, `record ${record.index} is the first sequence`);
                }

                if (!sequences.includes(sequence)) {
                    assert.equal(sequence, (startSequence + sequences.length) & 0xFFFF, `record ${record.index} is the next sequence`);
                    sequences.push(sequence);
                }

                packet = encodeSequenced(sequence, header.delta ?? 0, reencodeRequests(header.rest), header.acknowledgement);
            } else {
                packet = Uint8Array.from([0x00, ...reencodeRequests(header.rest)]);
            }

            assert.equal(toHex(encodeFrame(packet)), record.frame, `record ${record.index} re-encodes to its frame`);
        }

        assert.ok(sequences.length > 0, "the script has host requests");
    });
});
