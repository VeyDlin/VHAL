// The host side of the bootloader's VUB chain: the requests layer over the sessionless Reliable, over the CRC-16 transform and COBS framing,
// on a byte stream. The C++ chain is Common/Utilities/Bootloader/.test/size/SizeFlashVubDefault.cpp and the test chain of
// TestBootloaderVub.cpp: Requests (Open 4, one transfer), ReliableOf<96, 4> with Sessionless(), Retries(3), TimeoutMs(200), Window(4),
// Crc16Modbus, and Cobs. The host takes the same settings (bootloaderReliable, bootloaderTransfer).
//
// The host's deadline for a reply is the command's ReplyTimeoutMs (Vub/Commands.h), as the C++ requester arms it (Requester.h:2158). An
// upload's deadline is twice that while its parts go out, and it is armed again by each ask (Requester.h:2163). A download's deadline is
// armed again by each part, and when it passes with no part the parts asked and not held are asked again (Receive.h LoseAll); after
// stallAsks asks in a row with no new part the request ends with a timeout (Receiver.h StallAsks, the ASKs in a row).
//
// The chain is driven by its caller: feed() takes the bytes that the link received, process(nowMs) runs the timers and sends what is owed,
// and each request's promise settles with its final, a refusal or a timeout. A request holds one of the open slots (4), and a request
// when the slots are full is refused busy, as the requester refuses it (Requester.h FreeRequest).


import { cobsDecode, cobsEncode } from "./Cobs.ts";
import { crc16ModbusBytes } from "./Crc16.ts";
import { codes, decodeFinal, decodeInterim, decodePingReply, encodePingRequest, encodeRequest, kinds, RequestNumbers, resultOfCode, type RequestResult } from "./Requests.ts";
import { bootloaderReliable, type ReliableSettings, SessionlessReliable } from "./Reliable.ts";
import { bootloaderTransfer, decodeStart, DownloadReceiver, encodeAsk, encodeEnd, type AskOutcome, type PartSink, type ReceiveResult, type TransferSettings, type TransferSource, UploadSender } from "./Transfer.ts";


// A command of the bootloader as the chain sends it: its id on the wire, the deadline of its reply in milliseconds, whether it sends
// interims, and whether it carries an upload's source or a download's sink (Vub/Commands.h, DescribeBootloader).
export interface RequestCommand {
    readonly id: number;
    readonly replyTimeoutMs: number;
    readonly interim: boolean;
    readonly transfer: "none" | "upload" | "download";
}


export interface RequestOutcome {
    readonly result: RequestResult;
    readonly status: number;
    readonly body: Uint8Array;
}


export interface PingOutcome {
    readonly result: RequestResult;
    readonly roundTripUs: number;
}


export interface ChainSettings {
    readonly reliable: ReliableSettings;
    readonly transfer: TransferSettings;
    readonly openRequests: number;
    readonly pingTimeoutMs: number;
    readonly partsPerPoll: number;
}


// The settings of the bootloader's host chain (the C++ test chain): the Reliable and the transfers of the bootloader, four open requests, the
// layer's built-in ping timeout of 1000 ms (BuiltIn.h DefaultTimeoutMs), and four parts sent per poll, so a burst of asked parts does not
// fill the link's receive ring.
export const bootloaderChain: ChainSettings = {
    reliable: bootloaderReliable,
    transfer: bootloaderTransfer,
    openRequests: 4,
    pingTimeoutMs: 1000,
    partsPerPoll: 4
};


// The progress of a transfer, in bytes, as the caller sees it.
export type ProgressHandler = (bytes: number) => void;


export type InterimHandler = (index: number, status: number) => void;


type SlotKind = "request" | "upload" | "download" | "ping";


interface Slot {
    number: number;
    tag: number;
    kind: SlotKind;
    command: RequestCommand | undefined;
    deadlineMs: number;
    lastInterim: number;
    uploadEnded: boolean;
    dataTag: number;
    started: boolean;
    upload: UploadSender | undefined;
    download: DownloadReceiver | undefined;
    onInterim: InterimHandler | undefined;
    onProgress: ProgressHandler | undefined;
    settle: (outcome: RequestOutcome) => void;
    settlePing: (outcome: PingOutcome) => void;
}


export class Chain {
    private readonly settings: ChainSettings;

    private readonly write: (frame: Uint8Array) => void;

    private readonly now: () => number;

    private readonly numbers: RequestNumbers = new RequestNumbers();

    private readonly reliable: SessionlessReliable;

    private readonly slots: Slot[] = [];

    private readonly received: number[] = [];

    private nowMs: number = 0;


    constructor(settings: ChainSettings, write: (frame: Uint8Array) => void, now: () => number) {
        this.settings = settings;
        this.write = write;
        this.now = now;
        this.reliable = new SessionlessReliable(
            settings.reliable,
            (packet: Uint8Array): void => {
                this.write(encodeFrame(packet));
            },
            (payload: Uint8Array): void => {
                this.dispatch(payload);
            }
        );
    }


    // The number of requests that are open now.
    public get openCount(): number {
        return this.slots.length;
    }


    // The first number of the Reliable, which the host gives each run at random (SetStart, Reliable.h). It is refused once a packet was sent.
    public setStart(sequence: number): void {
        this.reliable.setStart(sequence);
    }


    // Takes the bytes the link received. A frame is the bytes up to a zero; a frame whose CRC is wrong is dropped, as the C++ transform drops it.
    public feed(bytes: Uint8Array): void {
        for (const byte of bytes) {
            if (byte !== 0x00) {
                this.received.push(byte);
                continue;
            }

            const frame: Uint8Array = Uint8Array.from(this.received.splice(0));

            if (frame.length > 0) {
                this.takeFrame(frame);
            }
        }
    }


    // Runs the timers at nowMs: the Reliable sends what it owes, the requests whose deadline passed end or wait, the uploads send the parts
    // asked for, and the downloads send their asks.
    public process(nowMs: number): void {
        this.nowMs = nowMs;
        this.reliable.process(nowMs);

        for (const slot of [...this.slots]) {
            if (this.slots.indexOf(slot) < 0) {
                continue;
            }

            this.serve(slot);

            if (this.slots.indexOf(slot) < 0) {
                continue;
            }

            if (nowMs >= slot.deadlineMs) {
                this.expire(slot);
            }
        }
    }


    // Drops the bytes of a frame that is partly received: the link lost its framing, so the rest of that frame cannot be read.
    public dropPartialFrame(): void {
        this.received.splice(0);
    }


    // A request of a command with no transfer. Its promise settles with the final, a refusal, or a timeout.
    public request(command: RequestCommand, body: Uint8Array, onInterim?: InterimHandler): Promise<RequestOutcome> {
        return new Promise<RequestOutcome>((resolve: (outcome: RequestOutcome) => void): void => {
            this.open("request", command, body, undefined, undefined, onInterim, undefined, resolve);
        });
    }


    // An upload: the request carries the START tail of the source, the device asks for the parts it wants, and the request's final ends it.
    public upload(command: RequestCommand, body: Uint8Array, source: TransferSource, onProgress?: ProgressHandler): Promise<RequestOutcome> {
        return new Promise<RequestOutcome>((resolve: (outcome: RequestOutcome) => void): void => {
            this.open("upload", command, body, source, undefined, undefined, onProgress, resolve);
        });
    }


    // A download: the device sends its START, then the parts that the host asks for, and its final ends the request. The parts go to sink.
    public download(command: RequestCommand, body: Uint8Array, sink: PartSink, onProgress?: ProgressHandler): Promise<RequestOutcome> {
        return new Promise<RequestOutcome>((resolve: (outcome: RequestOutcome) => void): void => {
            this.open("download", command, body, undefined, sink, undefined, onProgress, resolve);
        });
    }


    // A ping with padding bytes. The round trip is the time from the stamp that the request carries to its reply.
    public ping(padding: number): Promise<PingOutcome> {
        return new Promise<PingOutcome>((resolve: (outcome: PingOutcome) => void): void => {
            if (this.slots.length >= this.settings.openRequests) {
                resolve({ result: "busy", roundTripUs: 0 });
                return;
            }

            const { number, tag }: { number: number; tag: number } = this.numbers.take((candidate: number): boolean => this.isOpen(candidate));
            const stampUs: number = Math.round(this.now() * 1000) >>> 0;
            const slot: Slot = this.newSlot("ping", undefined, number, tag);
            slot.deadlineMs = this.nowMs + this.settings.pingTimeoutMs;
            slot.settlePing = resolve;
            this.slots.push(slot);
            this.sendSequenced(encodePingRequest(number, tag, stampUs, padding));
        });
    }


    private open(
        kind: "request" | "upload" | "download",
        command: RequestCommand,
        body: Uint8Array,
        source: TransferSource | undefined,
        sink: PartSink | undefined,
        onInterim: InterimHandler | undefined,
        onProgress: ProgressHandler | undefined,
        resolve: (outcome: RequestOutcome) => void
    ): void {
        if (this.slots.length >= this.settings.openRequests) {
            resolve({ result: "busy", status: 0, body: new Uint8Array(0) });
            return;
        }

        const { number, tag }: { number: number; tag: number } = this.numbers.take((candidate: number): boolean => this.isOpen(candidate));
        let tail: Uint8Array | undefined;
        let upload: UploadSender | undefined;

        if (kind === "upload" && source !== undefined) {
            upload = new UploadSender(source, this.settings.transfer);
            tail = upload.tail();
        }

        const slot: Slot = this.newSlot(kind, command, number, tag);
        slot.settle = resolve;
        slot.onInterim = onInterim;
        slot.onProgress = onProgress;
        slot.upload = upload;
        slot.deadlineMs = this.nowMs + this.replyTimeoutOf(slot);

        if (kind === "download" && sink !== undefined) {
            slot.download = new DownloadReceiver(this.settings.transfer, sink);
        }

        this.slots.push(slot);
        this.sendSequenced(encodeRequest(command.id, number, tag, body, tail));
    }


    private newSlot(kind: SlotKind, command: RequestCommand | undefined, number: number, tag: number): Slot {
        return {
            number,
            tag,
            kind,
            command,
            deadlineMs: 0,
            lastInterim: 0,
            uploadEnded: false,
            dataTag: 0,
            started: false,
            upload: undefined,
            download: undefined,
            onInterim: undefined,
            onProgress: undefined,
            settle: (): void => {
            },
            settlePing: (): void => {
            }
        };
    }


    // The deadline of a slot's reply: the command's reply timeout, twice as long while an upload's parts go out.
    private replyTimeoutOf(slot: Slot): number {
        const timeout: number = slot.command?.replyTimeoutMs ?? this.settings.pingTimeoutMs;

        if (slot.kind === "upload" && !slot.uploadEnded) {
            return 2 * timeout;
        }

        return timeout;
    }


    private isOpen(number: number): boolean {
        return this.slots.some((slot: Slot): boolean => slot.number === number);
    }


    // The sends of the open transfers: the parts of an upload, and the ask of a download.
    private serve(slot: Slot): void {
        if (slot.kind === "upload" && slot.upload !== undefined && !slot.uploadEnded) {
            for (let sent: number = 0; sent < this.settings.partsPerPoll; sent++) {
                const part: Uint8Array | undefined = slot.upload.nextPart(slot.number, slot.tag);

                if (part === undefined) {
                    break;
                }

                this.reliable.sendUnsequenced(part);
            }
        }

        if (slot.kind === "download" && slot.download !== undefined && slot.started && slot.command !== undefined) {
            const plan = slot.download.planAsk();

            if (plan !== undefined) {
                const packet: Uint8Array = encodeAsk(
                    kinds.ask,
                    slot.number,
                    slot.tag,
                    plan.done ? 0x01 : 0x00,
                    slot.dataTag,
                    plan.ranges,
                    slot.download.partWidth
                );
                this.sendSequenced(packet);
                slot.download.commitAsk(plan);
            }

            if (slot.download.stalled >= this.settings.transfer.stallAsks) {
                this.finish(slot, { result: "timeout", status: 0, body: new Uint8Array(0) });
            }
        }
    }


    // The deadline of a slot has passed. A download that has started loses the parts it asked for and asks again, with its deadline armed
    // again; any other request ends with a timeout.
    private expire(slot: Slot): void {
        if (slot.kind === "download" && slot.started && slot.download !== undefined) {
            slot.download.loseAll();
            slot.deadlineMs = this.nowMs + this.replyTimeoutOf(slot);
            return;
        }

        this.finish(slot, { result: "timeout", status: 0, body: new Uint8Array(0) });
    }


    // Removes a slot and settles its promise. A ping settles with its own outcome, and a timeout is a timeout.
    private finish(slot: Slot, outcome: RequestOutcome): void {
        const index: number = this.slots.indexOf(slot);

        if (index < 0) {
            return;
        }

        this.slots.splice(index, 1);

        if (slot.kind === "ping") {
            slot.settlePing({ result: outcome.result, roundTripUs: 0 });
            return;
        }

        slot.settle(outcome);
    }


    private sendSequenced(packet: Uint8Array): void {
        // A send that the Reliable gives up on has no answer to give: the request ends at its deadline, so the rejection is not kept.
        this.reliable.send(packet).catch((): void => {
        });
    }


    private takeFrame(frame: Uint8Array): void {
        let decoded: Uint8Array;

        try {
            decoded = cobsDecode(frame);
        } catch {
            return;
        }

        if (decoded.length < 3) {
            return;
        }

        const payload: Uint8Array = decoded.subarray(0, decoded.length - 2);
        const check: Uint8Array = crc16ModbusBytes(payload);

        if (check[0] !== decoded[decoded.length - 2] || check[1] !== decoded[decoded.length - 1]) {
            return;
        }

        this.reliable.receive(payload);
    }


    // Takes a payload of the Reliable: a packet of the requests layer, routed by its kind.
    private dispatch(payload: Uint8Array): void {
        const kind: number | undefined = payload[0];

        if (kind === kinds.interim) {
            this.takeInterim(payload);
        } else if (kind === kinds.final) {
            this.takeFinal(payload);
        } else if (kind === kinds.start) {
            this.takeStart(payload);
        } else if (kind === kinds.part) {
            this.takePart(payload);
        } else if (kind === kinds.uploadAsk) {
            this.takeUploadAsk(payload);
        }
    }


    private takeInterim(payload: Uint8Array): void {
        const interim = decodeInterim(payload);
        const slot: Slot | undefined = this.find(interim?.number, interim?.tag);

        if (interim === undefined || slot === undefined || slot.command === undefined || !slot.command.interim) {
            return;
        }

        if (interim.index === 0 || interim.index <= slot.lastInterim) {
            return;
        }

        slot.lastInterim = interim.index;
        slot.deadlineMs = this.nowMs + this.replyTimeoutOf(slot);
        slot.onInterim?.(interim.index, interim.status);
    }


    private takeFinal(payload: Uint8Array): void {
        const final = decodeFinal(payload);
        const slot: Slot | undefined = this.find(final?.number, final?.tag);

        if (final === undefined || slot === undefined) {
            return;
        }

        if (slot.kind === "ping") {
            this.takePingFinal(slot, payload);
            return;
        }

        this.finish(slot, {
            result: final.code === codes.ok ? "ok" : resultOfCode(final.code),
            status: final.status,
            body: final.body
        });
    }


    private takePingFinal(slot: Slot, payload: Uint8Array): void {
        const reply = decodePingReply(payload);
        const index: number = this.slots.indexOf(slot);

        if (index < 0) {
            return;
        }

        this.slots.splice(index, 1);

        if (reply === undefined) {
            slot.settlePing({ result: "invalidData", roundTripUs: 0 });
            return;
        }

        slot.settlePing({ result: "ok", roundTripUs: (Math.round(this.nowMs * 1000) - reply.stamp) >>> 0 });
    }


    // The START of a download: the transfer takes its size and width. A refused START ends the request with the refusal.
    private takeStart(payload: Uint8Array): void {
        const slot: Slot | undefined = this.find(readNumber(payload), payload[3]);
        const start = decodeStart(payload);

        if (slot === undefined || slot.download === undefined || slot.started || start === undefined) {
            return;
        }

        const taken: ReceiveResult = slot.download.takeStart(payload);

        if (taken !== "ok") {
            this.finish(slot, { result: taken === "invalidParameter" ? "invalidParameter" : "invalidData", status: 0, body: new Uint8Array(0) });
            return;
        }

        slot.started = true;
        slot.dataTag = start.dataTag;
        slot.deadlineMs = this.nowMs + this.replyTimeoutOf(slot);
    }


    private takePart(payload: Uint8Array): void {
        const slot: Slot | undefined = this.find(readNumber(payload), payload[3]);

        if (slot === undefined || slot.download === undefined || !slot.started) {
            return;
        }

        slot.download.takePart(payload);
        slot.deadlineMs = this.nowMs + this.replyTimeoutOf(slot);
        slot.onProgress?.(slot.download.receivedBytes);
    }


    // An ask of the device on an upload: its ranges are queued, and a done ask sends the END of the upload.
    private takeUploadAsk(payload: Uint8Array): void {
        const slot: Slot | undefined = this.find(readNumber(payload), payload[3]);

        if (slot === undefined || slot.upload === undefined || slot.uploadEnded) {
            return;
        }

        let outcome: AskOutcome;

        try {
            outcome = slot.upload.takeAsk(payload);
        } catch {
            this.finish(slot, { result: "invalidData", status: 0, body: new Uint8Array(0) });
            return;
        }

        if (outcome === "done") {
            slot.uploadEnded = true;
            this.sendSequenced(encodeEnd(slot.number, slot.tag, codes.ok));
        }

        slot.deadlineMs = this.nowMs + this.replyTimeoutOf(slot);
        slot.onProgress?.(slot.upload.progressBytes());
    }


    private find(number: number | undefined, tag: number | undefined): Slot | undefined {
        if (number === undefined || tag === undefined) {
            return undefined;
        }

        return this.slots.find((slot: Slot): boolean => slot.number === number && slot.tag === tag);
    }
}


// The frame of a packet of the Reliable: the packet, its CRC-16 low byte first, then COBS with its delimiter (Transform/Crc.h, Framing/Cobs.h).
export function encodeFrame(packet: Uint8Array): Uint8Array {
    const crc: Uint8Array = crc16ModbusBytes(packet);
    const withCrc: Uint8Array = new Uint8Array(packet.length + 2);
    withCrc.set(packet, 0);
    withCrc.set(crc, packet.length);
    return cobsEncode(withCrc);
}


function readNumber(payload: Uint8Array): number {
    return ((payload[2] ?? 0) << 8) | (payload[1] ?? 0);
}


