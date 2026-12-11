// The requests layer of the bootloader's VUB stack, the wire of its packets: REQUEST, INTERIM and FINAL, the request numbers and tags, the
// refusal codes and the built-in ping. The C++ side is Protocols/VUB/Requests/Wire.h (the values and the packet layouts) and the requester
// Protocols/VUB/Requests/Requester.h (the numbering and the handling of a FINAL and an INTERIM). The transfer packets (START, ASK, PART and
// END) are in Transfer.ts.
//
// A REQUEST is 01 id number(2) tag(1) body, with the upload tail after the body (Wire.h:17, Requester.h:1837 WriteHeader). An INTERIM is
// 02 number(2) tag(1) index(1) status(1) (Wire.h:18, Responder.h:624). A FINAL is 03 number(2) tag(1) code(1), and after an ok code a
// status(1) and the body (Wire.h:19, Requester.h:1173). Numbers are 16-bit and tags are 8-bit, and both are little-endian on the wire.


import { VbootError } from "../util/Errors.ts";


export interface KindTable {
    readonly request: number;
    readonly interim: number;
    readonly final: number;
    readonly event: number;
    readonly cancel: number;
    readonly start: number;
    readonly ask: number;
    readonly part: number;
    readonly end: number;
    readonly uploadAsk: number;
    readonly uploadPart: number;
}


// The kind is byte 0 of a packet of the requests layer (Wire.h:17 to 31).
export const kinds: KindTable = {
    request: 0x01,
    interim: 0x02,
    final: 0x03,
    event: 0x04,
    cancel: 0x05,
    start: 0x06,
    ask: 0x07,
    part: 0x08,
    end: 0x09,
    uploadAsk: 0x0A,
    uploadPart: 0x0B
};


export interface CodeTable {
    readonly ok: number;
    readonly cancelled: number;
    readonly notSupported: number;
    readonly invalidData: number;
    readonly busy: number;
    readonly timeout: number;
    readonly invalidParameter: number;
    readonly dataChanged: number;
}


// The FINAL code byte (Wire.h:51 to 60). Code 7 is the data-changed code; version 1 reads it as invalidData (see resultOfCode).
export const codes: CodeTable = {
    ok: 0,
    cancelled: 1,
    notSupported: 2,
    invalidData: 3,
    busy: 4,
    timeout: 5,
    invalidParameter: 6,
    dataChanged: 7
};


// The results a request can end with. These are the names of the C++ ResultStatus that the requests layer produces.
export type RequestResult =
    "ok"
    | "operationCancelled"
    | "notSupported"
    | "invalidData"
    | "busy"
    | "timeout"
    | "invalidParameter"
    | "noInit"
    | "notFound";


// The status byte of a FINAL that is ok: the values from 0xF0 are reserved, and a FINAL with one is invalidData (Requester.h:1173).
export const statusReservedFrom: number = 0xF0;

// The status of an INTERIM that refuses a cancel (Wire.h:61). The host does not cancel, so it never sees one.
export const statusCancelRefused: number = 0xF8;

// The index of an INTERIM is one byte, and it counts up from 1 (Responder.h:1248 to 1252, Requester.h:1291).
export const lastInterimIndex: number = 255;


// The result of a final code (Wire.h:ResultOfCode). Every code that version 1 does not name, the data-changed code included, is invalidData.
export function resultOfCode(code: number): RequestResult {
    if (code === codes.cancelled) {
        return "operationCancelled";
    }

    if (code === codes.notSupported) {
        return "notSupported";
    }

    if (code === codes.busy) {
        return "busy";
    }

    if (code === codes.timeout) {
        return "timeout";
    }

    if (code === codes.invalidParameter) {
        return "invalidParameter";
    }

    return "invalidData";
}


// The numbers and the tags of the requests of a run. Number 0 is never sent, so a number of 0 starts at 1 (Requester.h:1803). The number
// and the tag advance together, and the tag is the low byte of the count. A number that an open request still has is skipped, so a request
// never shares its number with one that is open (Requester.h:1846).
export class RequestNumbers {
    private nextNumber: number = 1;

    private nextTag: number = 1;


    // The number and the tag of the next request. The counter moves past them, since the request is sent with them.
    public take(isOpen: (number: number) => boolean): { number: number; tag: number } {
        let number: number = this.nextNumber;

        while (number === 0 || isOpen(number)) {
            number = successor(number);
        }

        const tag: number = this.nextTag;
        this.nextNumber = successor(number);
        this.nextTag = (this.nextTag + 1) & 0xFF;
        return { number, tag };
    }
}


function successor(number: number): number {
    return number === 0xFFFF ? 1 : number + 1;
}


// Writes a REQUEST: kind 01, the command id, the number, the tag, the body, and then the tail of an upload (empty for the others).
export function encodeRequest(id: number, number: number, tag: number, body: Uint8Array, tail?: Uint8Array): Uint8Array {
    const tailBytes: Uint8Array = tail ?? new Uint8Array(0);
    const packet: Uint8Array = new Uint8Array(5 + body.length + tailBytes.length);
    packet[0] = kinds.request;
    packet[1] = id & 0xFF;
    packet[2] = number & 0xFF;
    packet[3] = (number >>> 8) & 0xFF;
    packet[4] = tag & 0xFF;
    packet.set(body, 5);
    packet.set(tailBytes, 5 + body.length);
    return packet;
}


export interface RequestPacket {
    id: number;
    number: number;
    tag: number;
    body: Uint8Array;
}


// Reads a REQUEST: the kind, the command id, the number, the tag and the body. The tail of an upload is part of the body.
export function decodeRequest(packet: Uint8Array): RequestPacket | undefined {
    if (packet.length < 5 || packet[0] !== kinds.request) {
        return undefined;
    }

    return {
        id: packet[1] ?? 0,
        number: readNumber(packet, 2),
        tag: packet[4] ?? 0,
        body: packet.slice(5)
    };
}


export interface FinalPacket {
    number: number;
    tag: number;
    code: number;
    status: number;
    body: Uint8Array;
}


export interface InterimPacket {
    number: number;
    tag: number;
    index: number;
    status: number;
}


// Reads a FINAL. A code other than ok has no status and no body. An ok code has a status byte, which must not be in the reserved range,
// and the body after it. A packet of another kind, or one too short for its header, reads as undefined.
export function decodeFinal(packet: Uint8Array): FinalPacket | undefined {
    if (packet.length < 5 || packet[0] !== kinds.final) {
        return undefined;
    }

    const number: number = readNumber(packet, 1);
    const tag: number = packet[3] ?? 0;
    const code: number = packet[4] ?? 0;

    if (code !== codes.ok) {
        return { number, tag, code, status: 0, body: new Uint8Array(0) };
    }

    if (packet.length < 6) {
        return undefined;
    }

    const status: number = packet[5] ?? 0;

    if (status >= statusReservedFrom) {
        return { number, tag, code: codes.invalidData, status: 0, body: new Uint8Array(0) };
    }

    return { number, tag, code, status, body: packet.slice(6) };
}


// Reads an INTERIM. An interim whose status is reserved, other than the cancel refusal, is not an interim (undefined).
export function decodeInterim(packet: Uint8Array): InterimPacket | undefined {
    if (packet.length !== 6 || packet[0] !== kinds.interim) {
        return undefined;
    }

    const status: number = packet[5] ?? 0;

    if (status >= statusReservedFrom && status !== statusCancelRefused) {
        return undefined;
    }

    return {
        number: readNumber(packet, 1),
        tag: packet[3] ?? 0,
        index: packet[4] ?? 0,
        status
    };
}


// The built-in ping: a REQUEST with id 0xF0 whose body is the stamp, the sender's clock (4 bytes), and the padding after it (Wire.h,
// BuiltIn.h:23 to 27 and EncodePingRequest). The padding bytes are the low byte of each index, as the C++ side writes them.
export const pingId: number = 0xF0;
export const pingStampBytes: number = 4;
export const maxPingPadding: number = 16;


export function encodePingRequest(number: number, tag: number, stampUs: number, padding: number): Uint8Array {
    if (padding < 0 || padding > maxPingPadding) {
        throw new VbootError(`ping: a padding of ${padding} bytes is over ${maxPingPadding}`);
    }

    const packet: Uint8Array = new Uint8Array(5 + pingStampBytes + padding);
    packet[0] = kinds.request;
    packet[1] = pingId;
    packet[2] = number & 0xFF;
    packet[3] = (number >>> 8) & 0xFF;
    packet[4] = tag & 0xFF;
    writeStamp(packet, 5, stampUs);

    for (let index: number = 0; index < padding; index++) {
        packet[5 + pingStampBytes + index] = index & 0xFF;
    }

    return packet;
}


export interface PingReply {
    number: number;
    tag: number;
    stamp: number;
    padding: Uint8Array;
}


// Reads a ping reply: a FINAL with code ok, status 0, and the stamp and the padding the request had (Responder EncodePingReply,
// BuiltIn.h:190 to 201). A reply with a status, or with no stamp, is refused.
export function decodePingReply(packet: Uint8Array): PingReply | undefined {
    const final: FinalPacket | undefined = decodeFinal(packet);

    if (final === undefined || final.code !== codes.ok || packet[5] !== 0 || final.body.length < pingStampBytes) {
        return undefined;
    }

    return {
        number: final.number,
        tag: final.tag,
        stamp: readStamp(final.body, 0),
        padding: final.body.slice(pingStampBytes)
    };
}


function readNumber(packet: Uint8Array, at: number): number {
    return ((packet[at + 1] ?? 0) << 8) | (packet[at] ?? 0);
}


function writeStamp(target: Uint8Array, at: number, value: number): void {
    const stamp: number = value >>> 0;
    target[at] = stamp & 0xFF;
    target[at + 1] = (stamp >>> 8) & 0xFF;
    target[at + 2] = (stamp >>> 16) & 0xFF;
    target[at + 3] = (stamp >>> 24) & 0xFF;
}


function readStamp(source: Uint8Array, at: number): number {
    return ((source[at + 3] ?? 0) * 0x1000000) + (((source[at + 2] ?? 0) << 16) | ((source[at + 1] ?? 0) << 8) | (source[at] ?? 0));
}
