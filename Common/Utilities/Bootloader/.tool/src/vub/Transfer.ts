// The transfers of the requests layer: the upload sender (the START tail of the request, the UPLOAD PARTs that the device asks for, and the
// END) and the download receiver (the START, the PARTs and the ASKs for a Read). The wire is Protocols/VUB/Requests/Wire.h, and the logic is
// Requests/Sender.h (TransferSender: TakeAsk, TailPacket, PartPacket) and Requests/Receive.h and Receiver.h (the window, the asks and the
// stall). The C++ PC side sets the part size, the largest transfer, the ask queue and the window; the bootloader's chain uses the defaults of
// the layer for the rest (Layer/Requests.h:70 to 80), and bootloaderTransfer below mirrors them.
//
// A part is sent with no acknowledgement (Requester.h:594 and Responder.h:1482), so the receiver of a download takes the parts in any order
// (the link is not trusted to keep the order), and the sender of an upload sends the parts the device asks for, in the order asked. The
// device's sink takes only the next offset (Vub/ImageSink.h), and a part it does not take is asked again, which paces the sender.


import { VbootError } from "../util/Errors.ts";
import { codes, kinds } from "./Requests.ts";


export interface TransferSettings {
    partBytes: number;
    maxTransferBytes: number;
    askRanges: number;
    transferWindow: number;
    stallAsks: number;
    largestPacket: number;
}


// The settings of the bootloader's chain on both ends: TransferPartBytes (Vub/Commands.h), the defaults of the layer for the others, and the
// largest packet of the chain, which is the Reliable's payload (SizeFlashVubDefault.cpp, PayloadBytes 96).
export const bootloaderTransfer: TransferSettings = {
    partBytes: 48,
    maxTransferBytes: 16 * 1024 * 1024,
    askRanges: 4,
    transferWindow: 256,
    stallAsks: 8,
    largestPacket: 96
};


// A range of parts: its first part, and the count of parts after it (Wire.h, PartRange: length counts the first).
export interface PartRange {
    first: number;
    length: number;
}


// The data of an upload. size is its length, dataTag changes when the data does, and read copies the bytes at an offset.
export interface TransferSource {
    size: number;
    dataTag: number;
    read(offset: number, length: number): Uint8Array;
}


// Where a download writes its parts.
export type PartSink = (offset: number, bytes: Uint8Array) => void;


export type AskOutcome = "ignored" | "queued" | "done";


// The result of a download's packet: ok when it was taken or ignored, invalidData when it does not decode or does not fit its place, and
// invalidParameter when a START asks for more than the settings allow.
export type ReceiveResult = "ok" | "invalidData" | "invalidParameter";


export interface AskPlan {
    ranges: PartRange[];
    done: boolean;
}


const startSize: number = 15;
const startCrcSize: number = 19;
const askHeader: number = 10;
const partHeader: number = 4;
const uploadTailSize: number = 11;
const endSize: number = 5;
const askDoneFlag: number = 0x01;
const askResumeFlag: number = 0x02;
const maxRangeLength: number = 0xFFFF;


// The number of parts of a size: the last part may be shorter (Sender.h PartCount).
export function partCount(size: number, partBytes: number): number {
    return Math.floor(size / partBytes) + (size % partBytes !== 0 ? 1 : 0);
}


// The largest part index that a width of 1 to 4 bytes holds.
export function maxPartIndex(width: number): number {
    return 2 ** (8 * width) - 1;
}


// The smallest width, 1 to 4 bytes, whose part numbers hold maxIndex (Wire.h PartWidthFor).
export function partWidthFor(maxIndex: number): number {
    let width: number = 1;

    while (width < 4 && maxIndex > maxPartIndex(width)) {
        width++;
    }

    return width;
}


// The part width of the settings' largest transfer (Sender.h TailPacket and StartPacket).
export function partWidthOf(settings: TransferSettings): number {
    return partWidthFor(partCount(settings.maxTransferBytes, settings.partBytes) - 1);
}


// The START tail of an upload request: size(4), partBytes(2), width(1) and dataTag(4), little-endian (Wire.h EncodeUploadTail, 11 bytes).
// The request's number and tag come before it, so the tail carries none, and the upload has no CRC.
export function encodeUploadTail(size: number, partBytes: number, width: number, dataTag: number): Uint8Array {
    const tail: Uint8Array = new Uint8Array(uploadTailSize);
    writeUnsigned(tail, 0, size, 4);
    writeUnsigned(tail, 4, partBytes, 2);
    tail[6] = width;
    writeUnsigned(tail, 7, dataTag, 4);
    return tail;
}


// An END: kind 09, the number, the tag and the code (Wire.h EncodeEnd, 5 bytes without a CRC).
export function encodeEnd(number: number, tag: number, code: number): Uint8Array {
    const end: Uint8Array = new Uint8Array(endSize);
    end[0] = kinds.end;
    writeUnsigned(end, 1, number, 2);
    end[3] = tag;
    end[4] = code;
    return end;
}


// An UPLOAD PART: kind 0B, the number, the tag, the index in width bytes, and the bytes of the part (Wire.h EncodePartOfKind).
export function encodeUploadPart(number: number, tag: number, index: number, bytes: Uint8Array, width: number): Uint8Array {
    const packet: Uint8Array = new Uint8Array(partHeader + width + bytes.length);
    packet[0] = kinds.uploadPart;
    writeUnsigned(packet, 1, number, 2);
    packet[3] = tag;
    writeUnsigned(packet, partHeader, index, width);
    packet.set(bytes, partHeader + width);
    return packet;
}


// An ASK, of a download (kind 07) or an UPLOAD ASK (kind 0A): kind, number, tag, flags, dataTag, the count of ranges, then each range as
// first (width bytes) and length (2 bytes) (Wire.h EncodeAskOfKind). A done ask has no ranges.
export function encodeAsk(
    kind: number,
    number: number,
    tag: number,
    flags: number,
    dataTag: number,
    ranges: PartRange[],
    width: number
): Uint8Array {
    const rangeBytes: number = width + 2;
    const packet: Uint8Array = new Uint8Array(askHeader + ranges.length * rangeBytes);
    packet[0] = kind;
    writeUnsigned(packet, 1, number, 2);
    packet[3] = tag;
    packet[4] = flags;
    writeUnsigned(packet, 5, dataTag, 4);
    packet[9] = ranges.length;
    let at: number = askHeader;

    for (const range of ranges) {
        writeUnsigned(packet, at, range.first, width);
        writeUnsigned(packet, at + width, range.length, 2);
        at += rangeBytes;
    }

    return packet;
}


export interface AskFields {
    number: number;
    tag: number;
    flags: number;
    dataTag: number;
    ranges: PartRange[];
}


// Reads an ASK or an UPLOAD ASK (Wire.h DecodeAskOfKind): the count byte must match the bytes that follow it, and a range must not be empty.
// Returns undefined for another kind, a bad length, or a range of length 0.
export function decodeAsk(packet: Uint8Array, width: number): AskFields | undefined {
    if (packet.length < askHeader || (packet[0] !== kinds.ask && packet[0] !== kinds.uploadAsk)) {
        return undefined;
    }

    const rangeBytes: number = width + 2;
    const count: number = Math.floor((packet.length - askHeader) / rangeBytes);

    if ((packet.length - askHeader) % rangeBytes !== 0 || count !== packet[9]) {
        return undefined;
    }

    const ranges: PartRange[] = [];
    let at: number = askHeader;

    for (let index: number = 0; index < count; index++) {
        const range: PartRange = {
            first: readUnsigned(packet, at, width),
            length: readUnsigned(packet, at + width, 2)
        };

        if (range.length === 0) {
            return undefined;
        }

        ranges.push(range);
        at += rangeBytes;
    }

    return {
        number: readUnsigned(packet, 1, 2),
        tag: packet[3] ?? 0,
        flags: packet[4] ?? 0,
        dataTag: readUnsigned(packet, 5, 4),
        ranges
    };
}


export interface StartFields {
    number: number;
    tag: number;
    size: number;
    partBytes: number;
    width: number;
    dataTag: number;
}


// Reads the START of a download (Wire.h DecodeStart): 15 bytes, or 19 with a CRC that this stack does not use. A width that is not 1 to 4 bytes,
// or a part size of 0, is refused.
export function decodeStart(packet: Uint8Array): StartFields | undefined {
    if (packet[0] !== kinds.start || (packet.length !== startSize && packet.length !== startCrcSize)) {
        return undefined;
    }

    const start: StartFields = {
        number: readUnsigned(packet, 1, 2),
        tag: packet[3] ?? 0,
        size: readUnsigned(packet, 4, 4),
        partBytes: readUnsigned(packet, 8, 2),
        width: packet[10] ?? 0,
        dataTag: readUnsigned(packet, 11, 4)
    };

    if (start.width < 1 || start.width > 4 || start.partBytes === 0) {
        return undefined;
    }

    return start;
}


export interface PartFields {
    number: number;
    tag: number;
    index: number;
    bytes: Uint8Array;
}


// Reads a PART of a download (Wire.h DecodePartOfKind): the index in width bytes, then the data, which must not be empty.
export function decodePart(packet: Uint8Array, width: number): PartFields | undefined {
    if (packet[0] !== kinds.part || packet.length <= partHeader + width) {
        return undefined;
    }

    return {
        number: readUnsigned(packet, 1, 2),
        tag: packet[3] ?? 0,
        index: readUnsigned(packet, partHeader, width),
        bytes: packet.subarray(partHeader + width)
    };
}


// The sender of an upload, held for the request of the upload (Sender.h TransferSender with the upload direction). It gives the START tail,
// queues the ranges that the device asks for, and reads each part from the source as it is sent.
export class UploadSender {
    public failure: number = 0;

    private readonly source: TransferSource;

    private readonly settings: TransferSettings;

    private readonly width: number;

    private readonly asks: PartRange[] = [];

    private confirmed: number = 0;


    constructor(source: TransferSource, settings: TransferSettings) {
        this.source = source;
        this.settings = settings;
        this.width = partWidthOf(settings);
    }


    // The START tail to append to the upload request.
    public tail(): Uint8Array {
        return encodeUploadTail(this.source.size, this.settings.partBytes, this.width, this.source.dataTag);
    }


    // Takes one packet of the device. An ask of another kind is ignored. An ask that does not decode is invalidData, which the caller
    // reports as a failed request. A data tag that is not the source's fails the transfer with the data-changed code. A done ask ends the
    // queue with the whole source confirmed.
    public takeAsk(packet: Uint8Array): AskOutcome {
        if (packet[0] !== kinds.uploadAsk) {
            return "ignored";
        }

        if (packet.length < askHeader) {
            throw new VbootError("invalidData: an upload ask is shorter than its header");
        }

        if ((packet[9] ?? 0) > this.settings.askRanges) {
            return "ignored";
        }

        const ask: AskFields | undefined = decodeAsk(packet, this.width);

        if (ask === undefined) {
            throw new VbootError("invalidData: an upload ask does not decode");
        }

        if (this.failure !== 0) {
            return "ignored";
        }

        if (ask.dataTag !== this.source.dataTag) {
            this.failure = codes.dataChanged;
            return "ignored";
        }

        if ((ask.flags & askResumeFlag) !== 0) {
            this.asks.length = 0;
        }

        if ((ask.flags & askDoneFlag) !== 0) {
            this.confirmed = this.source.size;
            return "done";
        }

        const parts: number = partCount(this.source.size, this.settings.partBytes);

        for (const range of ask.ranges) {
            if (range.first >= parts || range.length > parts - range.first) {
                return "ignored";
            }
        }

        if (this.asks.length + ask.ranges.length > this.settings.askRanges) {
            return "ignored";
        }

        for (const range of ask.ranges) {
            this.asks.push({ first: range.first, length: range.length });
        }

        if (ask.ranges.length > 0) {
            this.confirmed = Math.min(this.source.size, (ask.ranges[0]?.first ?? 0) * this.settings.partBytes);
        }

        return "queued";
    }


    // The next UPLOAD PART of the queue, read from the source, or undefined when nothing is asked or the transfer has failed.
    public nextPart(number: number, tag: number): Uint8Array | undefined {
        const head: PartRange | undefined = this.asks[0];

        if (head === undefined || this.failure !== 0) {
            return undefined;
        }

        const offset: number = head.first * this.settings.partBytes;
        const bytes: number = Math.min(this.settings.partBytes, this.source.size - offset);
        const packet: Uint8Array = encodeUploadPart(number, tag, head.first, this.source.read(offset, bytes), this.width);
        head.first++;
        head.length--;

        if (head.length === 0) {
            this.asks.shift();
        }

        return packet;
    }


    // The bytes the device has asked for so far: the first part of the last ask, or the whole source once the ask says done.
    public progressBytes(): number {
        return this.confirmed;
    }
}


// The receiver of a download, held for the request of a Read (Receiver.h with the download direction). It takes the START, writes each part
// at its offset as it arrives, and plans the asks of the parts its window does not hold yet. A part is written once, and parts may arrive in
// any order.
export class DownloadReceiver {
    private readonly settings: TransferSettings;

    private readonly sink: PartSink;

    private readonly held: boolean[];

    private readonly asked: boolean[];

    private started: boolean = false;

    private size: number = 0;

    private partBytes: number = 0;

    private width: number = 1;

    private totalParts: number = 0;

    private base: number = 0;

    private doneSent: boolean = false;

    private stallCount: number = 0;


    constructor(settings: TransferSettings, sink: PartSink) {
        this.settings = settings;
        this.sink = sink;
        this.held = new Array<boolean>(settings.transferWindow).fill(false);
        this.asked = new Array<boolean>(settings.transferWindow).fill(false);
    }


    // The number of parts of the transfer, once its START is taken.
    public get parts(): number {
        return this.totalParts;
    }


    // The asks in a row with no new part. The caller ends the transfer with a timeout when it reaches the settings' stallAsks.
    public get stalled(): number {
        return this.stallCount;
    }


    // The part number width of the START, which the asks and the parts of the transfer use.
    public get partWidth(): number {
        return this.width;
    }


    // The bytes received in order: every byte below the first part that is not held yet.
    public get receivedBytes(): number {
        return Math.min(this.size, this.base * this.partBytes);
    }


    // Takes the START of the transfer. A START over the largest transfer, or whose width cannot hold its parts, is refused.
    public takeStart(packet: Uint8Array): ReceiveResult {
        const start: StartFields | undefined = decodeStart(packet);

        if (start === undefined) {
            return "invalidData";
        }

        if (start.size > this.settings.maxTransferBytes) {
            return "invalidParameter";
        }

        const parts: number = partCount(start.size, start.partBytes);
        const largestParts: number = partCount(this.settings.maxTransferBytes, start.partBytes);

        if (start.width > partWidthFor(largestParts - 1)) {
            return "invalidParameter";
        }

        if (parts > 0 && parts - 1 > maxPartIndex(start.width)) {
            return "invalidParameter";
        }

        if (start.partBytes + partHeader + start.width > this.settings.largestPacket) {
            return "invalidParameter";
        }

        this.started = true;
        this.size = start.size;
        this.partBytes = start.partBytes;
        this.width = start.width;
        this.totalParts = parts;
        return "ok";
    }


    // Takes one PART. A part outside the window, or one already held, is ignored. A part whose bytes do not fit its place is invalidData.
    // A part that arrives counts as progress, so the stall count starts again.
    public takePart(packet: Uint8Array): ReceiveResult {
        if (!this.started) {
            return "ok";
        }

        const part: PartFields | undefined = decodePart(packet, this.width);

        if (part === undefined) {
            return "invalidData";
        }

        if (part.index >= this.totalParts || !this.inWindow(part.index) || this.held[this.slotOf(part.index)] === true) {
            return "ok";
        }

        if (part.bytes.length !== this.partLength(part.index)) {
            return "invalidData";
        }

        this.sink(part.index * this.partBytes, part.bytes);
        this.held[this.slotOf(part.index)] = true;
        this.asked[this.slotOf(part.index)] = false;
        this.stallCount = 0;
        this.advance();
        return "ok";
    }


    // The ask of the next step: the done ask once every part is held, or the ranges of the window that are neither held nor asked. Nothing is
    // planned while the window has half of its parts asked, so the sender is not flooded. The plan is sent, then given to commitAsk.
    public planAsk(): AskPlan | undefined {
        if (!this.started) {
            return undefined;
        }

        if (this.base === this.totalParts) {
            return this.doneSent ? undefined : { ranges: [], done: true };
        }

        if (this.outstanding() >= this.settings.transferWindow / 2) {
            return undefined;
        }

        const ranges: PartRange[] = this.candidates();

        return ranges.length === 0 ? undefined : { ranges, done: false };
    }


    // Records a sent ask: its parts are asked, or the done flag is recorded. Each ask counts toward the stall.
    public commitAsk(plan: AskPlan): void {
        if (plan.done) {
            this.doneSent = true;
        }

        for (const range of plan.ranges) {
            for (let index: number = range.first; index < range.first + range.length; index++) {
                this.asked[this.slotOf(index)] = true;
            }
        }

        this.stallCount++;
    }


    // The reply timeout passed with no part: every part asked and not held is lost, and is asked again by the next plan.
    public loseAll(): void {
        const end: number = this.end();

        for (let index: number = this.base; index < end; index++) {
            this.asked[this.slotOf(index)] = false;
        }
    }


    private inWindow(index: number): boolean {
        return index >= this.base && index - this.base < this.settings.transferWindow;
    }


    private slotOf(index: number): number {
        return index % this.settings.transferWindow;
    }


    // The end of the window: its last index plus one, or the count of parts when that is nearer.
    private end(): number {
        return Math.min(this.base + this.settings.transferWindow, this.totalParts);
    }


    private outstanding(): number {
        let count: number = 0;
        const end: number = this.end();

        for (let index: number = this.base; index < end; index++) {
            if (this.asked[this.slotOf(index)] === true) {
                count++;
            }
        }

        return count;
    }


    // The ranges of the window that are neither held nor asked, in order, at most askRanges of them.
    private candidates(): PartRange[] {
        const ranges: PartRange[] = [];
        const end: number = this.end();
        let index: number = this.base;

        while (index < end && ranges.length < this.settings.askRanges) {
            if (this.isFree(index)) {
                const first: number = index;

                while (index < end && index - first < maxRangeLength && this.isFree(index)) {
                    index++;
                }

                ranges.push({ first, length: index - first });
            } else {
                index++;
            }
        }

        return ranges;
    }


    private isFree(index: number): boolean {
        return this.held[this.slotOf(index)] !== true && this.asked[this.slotOf(index)] !== true;
    }


    // Moves the base over the parts that are held, so the window moves up and its slots are free again.
    private advance(): void {
        while (this.base < this.totalParts && this.held[this.slotOf(this.base)] === true) {
            this.held[this.slotOf(this.base)] = false;
            this.base++;
        }
    }


    private partLength(index: number): number {
        return Math.min(this.partBytes, this.size - index * this.partBytes);
    }
}


// The unsigned integer of width bytes at the offset, little-endian. Widths of up to 4 bytes are read as numbers.
function readUnsigned(bytes: Uint8Array, offset: number, width: number): number {
    let value: number = 0;

    for (let byte: number = 0; byte < width; byte++) {
        value += (bytes[offset + byte] ?? 0) * 2 ** (8 * byte);
    }

    return value;
}


// Writes the unsigned integer of width bytes at the offset, little-endian. A value that does not fit is refused.
function writeUnsigned(bytes: Uint8Array, offset: number, value: number, width: number): void {
    if (!Number.isInteger(value) || value < 0 || value > maxPartIndex(width)) {
        throw new VbootError(`value ${value} does not fit in ${width} bytes`);
    }

    for (let byte: number = 0; byte < width; byte++) {
        bytes[offset + byte] = Math.floor(value / 2 ** (8 * byte)) & 0xFF;
    }
}

