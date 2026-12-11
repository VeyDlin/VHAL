// A device for the client tests: it speaks the bootloader's VUB chain (COBS, CRC-16, the sessionless Reliable and the requests) on a
// Transport, and answers the commands with the replies the tests give it. It is not the bootloader: the end-to-end tests run the C++
// simulator. It records what the host sends, and it counts the requests that arrive while an earlier one still waits for its reply.

import { encodeFrame } from "../../src/vub/Chain.ts";
import { cobsDecode } from "../../src/vub/Cobs.ts";
import { crc16ModbusBytes } from "../../src/vub/Crc16.ts";
import { decodeRequest, kinds } from "../../src/vub/Requests.ts";
import { bootloaderReliable, SessionlessReliable } from "../../src/vub/Reliable.ts";
import { bootloaderTransfer, encodeAsk, partWidthOf, type PartRange } from "../../src/vub/Transfer.ts";
import type { Transport } from "../../src/transport/Transport.ts";


const width: number = partWidthOf(bootloaderTransfer);
const pingId: number = 0xF0;
const deviceTickMs: number = 5;


export interface FakeDeviceOptions {
    // The body of the GetInfo answer (the fields of Vub/Commands.h InfoReply)
    infoBody: Uint8Array;
    // The status byte that each command answers with; a command that is not listed answers Success
    statuses?: Map<number, number>;
    // How long a command waits before its answer, in milliseconds: requests that overlap are counted
    answerDelayMs?: number;
    // false: the device answers with the old packet protocol's bytes and no VUB frame
    speaksVub?: boolean;
    // true: the device answers the ping and takes every other request without an answer
    silent?: boolean;
}


interface Upload {
    number: number;
    tag: number;
    size: number;
    partBytes: number;
    parts: number;
    dataTag: number;
    received: Set<number>;
}


function readLe(bytes: Uint8Array, at: number, count: number): number {
    let value: number = 0;

    for (let index: number = count - 1; index >= 0; index--) {
        value = value * 256 + (bytes[at + index] ?? 0);
    }

    return value;
}


// The packet of a host frame, with its CRC checked; undefined for a frame that is broken
function packetOf(frame: Uint8Array): Uint8Array | undefined {
    try {
        const decoded: Uint8Array = cobsDecode(frame.subarray(0, frame.length - 1));

        if (decoded.length < 3) {
            return undefined;
        }

        const payload: Uint8Array = decoded.subarray(0, decoded.length - 2);
        const check: Uint8Array = crc16ModbusBytes(payload);

        if (check[0] !== decoded[decoded.length - 2] || check[1] !== decoded[decoded.length - 1]) {
            return undefined;
        }

        return payload;
    } catch {
        return undefined;
    }
}


export class FakeVubDevice implements Transport {
    public readonly name: string = "fake";

    // Every frame the host sent, in order
    public readonly sent: Uint8Array[] = [];

    // The image the host uploaded, and whether the upload ended
    public uploaded: Uint8Array = new Uint8Array(0);

    public uploadEnded: boolean = false;

    // The requests that arrived while another request still waited for its answer
    public overlaps: number = 0;

    // The command ids in the order they arrived
    public readonly commandIds: number[] = [];

    private readonly options: FakeDeviceOptions;

    private readonly reliable: SessionlessReliable;

    private dataListener: ((data: Uint8Array) => void) | null = null;

    private ticker: ReturnType<typeof setInterval> | null = null;

    private waiting: number = 0;

    private upload: Upload | undefined = undefined;


    constructor(options: FakeDeviceOptions) {
        this.options = options;
        this.reliable = new SessionlessReliable(
            bootloaderReliable,
            (packet: Uint8Array): void => {
                this.emit(encodeFrame(packet));
            },
            (payload: Uint8Array): void => {
                this.dispatch(payload);
            }
        );
    }


    public open(): Promise<void> {
        this.ticker = setInterval((): void => {
            this.reliable.process(performance.now());
        }, deviceTickMs);
        return Promise.resolve();
    }


    public close(): Promise<void> {
        if (this.ticker !== null) {
            clearInterval(this.ticker);
            this.ticker = null;
        }

        return Promise.resolve();
    }


    public send(message: Uint8Array): Promise<void> {
        this.sent.push(Uint8Array.from(message));

        if (this.options.speaksVub === false) {
            setImmediate((): void => {
                this.emitBytes(Uint8Array.from([0xBB, 0x01, 0x02, 0x00, 0x03, 0x00]));
            });
            return Promise.resolve();
        }

        const payload: Uint8Array | undefined = packetOf(message);

        if (payload !== undefined) {
            this.reliable.receive(payload);
        }

        return Promise.resolve();
    }


    public setDataListener(listener: (data: Uint8Array) => void): void {
        this.dataListener = listener;
    }


    public setResetListener(): void {
    }


    private emit(frame: Uint8Array): void {
        setImmediate((): void => {
            this.emitBytes(frame);
        });
    }


    private emitBytes(bytes: Uint8Array): void {
        this.dataListener?.(bytes);
    }


    private dispatch(payload: Uint8Array): void {
        const kind: number = payload[0] ?? 0;

        if (kind === kinds.request) {
            this.request(payload);
        } else if (kind === kinds.uploadPart) {
            this.uploadPart(payload);
        } else if (kind === kinds.end) {
            this.end();
        }
    }


    private request(payload: Uint8Array): void {
        const request = decodeRequest(payload);

        if (request === undefined) {
            return;
        }

        this.commandIds.push(request.id);

        if (this.waiting > 0) {
            this.overlaps++;
        }

        this.waiting++;
        const delay: number = this.options.answerDelayMs ?? 0;
        setTimeout((): void => {
            this.waiting--;
            this.answer(request.id, request.number, request.tag, request.body);
        }, delay);
    }


    private answer(id: number, number: number, tag: number, body: Uint8Array): void {
        // A silent device still answers the ping, which the client sends when it opens
        if (this.options.silent === true && id !== pingId) {
            return;
        }

        if (id === pingId) {
            this.final(number, tag, 0, 0, body);
            return;
        }

        if (id === 0x11) {
            this.startUpload(number, tag, body);
            return;
        }

        if (id === 0x02) {
            this.final(number, tag, 0, 0, this.options.infoBody);
            return;
        }

        // GetStatus answers the state and the bytes received; every other command answers an empty body
        const replyBody: Uint8Array = id === 0x30 ? new Uint8Array(8) : new Uint8Array(0);
        this.final(number, tag, 0, this.statusOf(id), replyBody);
    }


    private statusOf(id: number): number {
        return this.options.statuses?.get(id) ?? 0;
    }


    private final(number: number, tag: number, code: number, status: number, body: Uint8Array): void {
        const packet: Uint8Array = code === 0
            ? Uint8Array.from([kinds.final, number & 0xFF, (number >>> 8) & 0xFF, tag, code, status, ...body])
            : Uint8Array.from([kinds.final, number & 0xFF, (number >>> 8) & 0xFF, tag, code]);
        this.reliable.send(packet).catch((): void => {
        });
    }


    private startUpload(number: number, tag: number, tail: Uint8Array): void {
        const size: number = readLe(tail, 0, 4);
        const partBytes: number = readLe(tail, 4, 2);
        const parts: number = Math.ceil(size / partBytes);
        const dataTag: number = readLe(tail, 7, 4);
        this.uploaded = new Uint8Array(size);
        this.upload = { number, tag, size, partBytes, parts, dataTag, received: new Set<number>() };
        const ranges: PartRange[] = parts > 0 ? [{ first: 0, length: parts }] : [];
        this.reliable.send(encodeAsk(kinds.uploadAsk, number, tag, 0x00, dataTag, ranges, width)).catch((): void => {
        });
    }


    private uploadPart(payload: Uint8Array): void {
        const upload: Upload | undefined = this.upload;

        if (upload === undefined) {
            return;
        }

        const index: number = readLe(payload, 4, width);
        const bytes: Uint8Array = payload.subarray(4 + width);
        this.uploaded.set(bytes, index * upload.partBytes);
        upload.received.add(index);

        if (upload.received.size === upload.parts) {
            this.reliable.send(encodeAsk(kinds.uploadAsk, upload.number, upload.tag, 0x01, upload.dataTag, [], width)).catch((): void => {
            });
        }
    }


    // The host's END ends the upload: the device answers the request of the upload with its final
    private end(): void {
        const upload: Upload | undefined = this.upload;

        if (upload === undefined) {
            return;
        }

        this.uploadEnded = true;
        this.final(upload.number, upload.tag, 0, this.statusOf(0x11), new Uint8Array(0));
    }
}
