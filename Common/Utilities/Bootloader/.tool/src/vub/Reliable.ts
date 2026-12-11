import { VbootError } from "../util/Errors.ts";


// The sessionless Reliable of the bootloader's VUB stack: Protocols/VUB/Layer/Reliable.h with Sessionless() (no sync, boot value, tag or
// resync), 16-bit numbers and no in-order option. The device side (SizeFlashVubDefault.cpp, TestBootloaderVub.cpp) has the same options,
// so both ends must match. The wire is in the wiki page Layer/Reliable.md, section "Without sessions".
//
// A sequenced packet is 01 number(2) delta(1) payload. The delta is the sequence less the oldest unsettled number (Reliable.h, BaseDelta).
// An acknowledgement rides on a packet as 02 after the flags, so 03 number(2) delta(1) ack(2) payload. An acknowledgement alone is 12
// ack(2), which the layer sends for each packet it owes (Reliable.h, FlushAcknowledgements). Resends follow the timeout: a packet is sent
// once and resent after each timeout, up to the retries, then it is reported retryExhausted (Reliable.h, RunTimers).
//
// The host side picks the window and the timer of the device (ReliableOf<96, 4> with Retries(3), TimeoutMs(200), Window(4)). The host
// keeps the same window, so it never has more packets in flight than the device's receiver accepts ahead of its oldest gap.


export interface ReliableSettings {
    window: number;
    retries: number;
    timeoutMs: number;
    payloadBytes: number;
}


// The settings of the bootloader's stack (TestBootloaderVub.cpp, SizeFlashVubDefault.cpp).
export const bootloaderReliable: ReliableSettings = {
    window: 4,
    retries: 3,
    timeoutMs: 200,
    payloadBytes: 96
};


const sequencedFlag: number = 0x01;
const acknowledgesFlag: number = 0x02;
const syncFlag: number = 0x04;
const resyncFlag: number = 0x08;
const controlFlag: number = 0x10;
const acknowledgementOnlyFlags: number = controlFlag | acknowledgesFlag;
const sequenceMask: number = 0xFFFF;
const halfRange: number = 0x8000;


interface Slot {
    sequence: number;
    packet: Uint8Array;
    attempts: number;
    dueMs: number;
    resolve: () => void;
    reject: (error: Error) => void;
}


interface Queued {
    payload: Uint8Array;
    resolve: () => void;
    reject: (error: Error) => void;
}


export class SessionlessReliable {
    private readonly settings: ReliableSettings;

    private readonly transmit: (packet: Uint8Array) => void;

    private readonly deliver: (payload: Uint8Array) => void;

    private readonly queue: Queued[] = [];

    private readonly pending: Slot[] = [];

    private readonly owed: number[] = [];

    private nextSequence: number = 0;

    private started: boolean = false;

    private nowMs: number = 0;

    private open: boolean = false;

    private base: number = 0;

    private seen: number = 0;


    constructor(
        settings: ReliableSettings,
        transmit: (packet: Uint8Array) => void,
        deliver: (payload: Uint8Array) => void
    ) {
        this.settings = settings;
        this.transmit = transmit;
        this.deliver = deliver;
    }


    // The number of packets in flight, not counting the ones queued for a window slot.
    public get pendingCount(): number {
        return this.pending.length;
    }


    // The number of the first packet. The host gives a random one for each run (Reliable.h, SetStart). It is refused after a packet was sent.
    public setStart(sequence: number): void {
        if (this.started) {
            throw new VbootError("SetStart after a packet was sent: the first number must be set before the run starts");
        }

        this.nextSequence = sequence & sequenceMask;
    }


    // Sends one payload with delivery. The promise resolves when the device acknowledges it, and rejects when no acknowledgement came
    // after the last resend (retryExhausted) or the payload is too long (messageTooLong).
    public send(payload: Uint8Array): Promise<void> {
        if (payload.length > this.settings.payloadBytes) {
            return Promise.reject(new VbootError(`messageTooLong: a payload of ${payload.length} bytes is over ${this.settings.payloadBytes}`));
        }

        return new Promise<void>((resolve: () => void, reject: (error: Error) => void): void => {
            this.queue.push({ payload: Uint8Array.from(payload), resolve, reject });
            this.fillWindow();
        });
    }


    // Sends one payload with no sequence number: it is not kept, so it has no delivery and is never resent. The PARTs of a transfer are sent
    // this way (Requester.h:594, Responder.h:1482). An acknowledgement owed to the peer rides on it as 02 number(2), as the C++ header does
    // for a packet with no sequence (Layer/Reliable.h, Add with the no-acknowledgement flag).
    public sendUnsequenced(payload: Uint8Array): void {
        if (payload.length > this.settings.payloadBytes) {
            throw new VbootError(`messageTooLong: a payload of ${payload.length} bytes is over ${this.settings.payloadBytes}`);
        }

        const owedNumber: number | undefined = this.owed.shift();

        if (owedNumber === undefined) {
            this.transmit(withHead([0x00], payload));
            return;
        }

        this.transmit(withHead([acknowledgesFlag, owedNumber & 0xFF, (owedNumber >>> 8) & 0xFF], payload));
    }


    // Takes one packet of the layer below. An acknowledgement settles the packet of its number; a sequenced packet is passed up once, and
    // its acknowledgement is owed. A packet with no sequence is passed up at once, and owes nothing (Reliable.h, TakeSessionless).
    public receive(packet: Uint8Array): void {
        const flags: number | undefined = packet[0];

        if (flags === undefined) {
            return;
        }

        if (flags === acknowledgementOnlyFlags) {
            if (packet.length !== 3) {
                return;
            }

            this.acknowledge(readSequence(packet, 1));
            return;
        }

        if ((flags & 0xE0) !== 0 || (flags & (syncFlag | resyncFlag | controlFlag)) !== 0) {
            return;
        }

        const sequenced: boolean = (flags & sequencedFlag) !== 0;
        const acknowledges: boolean = (flags & acknowledgesFlag) !== 0;
        let at: number = 1;
        let sequence: number = 0;
        let delta: number = 0;

        if (sequenced) {
            if (packet.length < at + 3) {
                return;
            }

            sequence = readSequence(packet, at);
            delta = packet[at + 2] ?? 0;
            at += 3;
        }

        if (acknowledges) {
            if (packet.length < at + 2) {
                return;
            }

            this.acknowledge(readSequence(packet, at));
            at += 2;
        }

        if (!sequenced) {
            this.deliver(packet.subarray(at));
            return;
        }

        if (this.receiveSequenced(sequence, delta)) {
            this.deliver(packet.subarray(at));
        }
    }


    // Runs the timers at nowMs: sends the owed acknowledgements, resends the packets whose timeout has run out, and gives up on those that
    // had their last resend. The clock is the caller's, so the tests give it.
    public process(nowMs: number): void {
        this.nowMs = nowMs;

        for (const number of this.owed.splice(0)) {
            this.transmit(encodeAcknowledgement(number));
        }

        for (const slot of [...this.pending]) {
            if (nowMs < slot.dueMs) {
                continue;
            }

            if (slot.attempts > this.settings.retries) {
                this.removePending(slot);
                slot.reject(new VbootError(`retryExhausted: no acknowledgement of packet ${slot.sequence} after ${slot.attempts} sends`));
                continue;
            }

            this.sendSlot(slot);
        }

        this.fillWindow();
    }


    private fillWindow(): void {
        while (this.queue.length > 0 && this.pending.length < this.settings.window) {
            const item: Queued | undefined = this.queue.shift();

            if (item === undefined) {
                return;
            }

            const sequence: number = this.nextSequence;
            const oldest: number = this.pending[0]?.sequence ?? sequence;
            const delta: number = (sequence - oldest) & 0xFF;
            this.nextSequence = (sequence + 1) & sequenceMask;
            this.started = true;

            // An owed acknowledgement rides on the first packet sent after it, as the C++ layer does; a retransmission repeats the packet
            const owedNumber: number | undefined = this.owed.shift();
            const packet: Uint8Array = encodeSequenced(sequence, delta, item.payload, owedNumber);

            const slot: Slot = {
                sequence,
                packet,
                attempts: 0,
                dueMs: 0,
                resolve: item.resolve,
                reject: item.reject
            };

            this.pending.push(slot);
            this.sendSlot(slot);
        }
    }


    private sendSlot(slot: Slot): void {
        this.transmit(slot.packet);
        slot.attempts++;
        slot.dueMs = this.nowMs + this.settings.timeoutMs;
    }


    private acknowledge(sequence: number): void {
        const slot: Slot | undefined = this.pending.find((candidate: Slot): boolean => candidate.sequence === sequence);

        if (slot === undefined) {
            return;
        }

        this.removePending(slot);
        slot.resolve();
        this.fillWindow();
    }


    private removePending(slot: Slot): void {
        const index: number = this.pending.indexOf(slot);

        if (index >= 0) {
            this.pending.splice(index, 1);
        }
    }


    // The receiving side (Reliable.h, ReceiveSequenced, sessionless branch). The first packet opens the base at its window base. A packet
    // of the same run is at most one window behind the base; a larger distance is a restart of the sender, and the base is opened again.
    // Returns true when the packet goes up: it is inside the window and not a duplicate.
    private receiveSequenced(sequence: number, delta: number): boolean {
        const senderBase: number = (sequence - delta) & sequenceMask;

        if (!this.open) {
            this.openBase(senderBase);
        } else {
            const behind: number = (this.base - senderBase) & sequenceMask;

            if (behind > this.settings.window && behind <= halfRange) {
                this.openBase(senderBase);
            } else if (behind > halfRange) {
                this.moveBase(senderBase);
            }
        }

        const ahead: number = (sequence - this.base) & sequenceMask;

        if (ahead < this.settings.window) {
            this.owed.push(sequence);
            const bit: number = 1 << ahead;

            if ((this.seen & bit) !== 0) {
                return false;
            }

            if (ahead === 0) {
                this.advanceBase();
            } else {
                this.seen |= bit;
            }

            return true;
        }

        const behind: number = (this.base - sequence) & sequenceMask;

        if (behind >= 1 && behind <= this.settings.window) {
            this.owed.push(sequence);
        }

        return false;
    }


    private openBase(base: number): void {
        this.open = true;
        this.base = base;
        this.seen = 0;
    }


    private moveBase(target: number): void {
        const shift: number = (target - this.base) & sequenceMask;
        this.seen = shift >= 32 ? 0 : this.seen >>> shift;
        this.base = target;

        if ((this.seen & 1) !== 0) {
            this.advanceBase();
        }
    }


    private advanceBase(): void {
        this.base = (this.base + 1) & sequenceMask;
        this.seen >>>= 1;

        while ((this.seen & 1) !== 0) {
            this.base = (this.base + 1) & sequenceMask;
            this.seen >>>= 1;
        }
    }
}


function readSequence(packet: Uint8Array, at: number): number {
    return ((packet[at + 1] ?? 0) << 8) | (packet[at] ?? 0);
}


// The packet of an acknowledgement alone: 12 number(2), which acknowledges the packet of that number.
export function encodeAcknowledgement(sequence: number): Uint8Array {
    return Uint8Array.from([acknowledgementOnlyFlags, sequence & 0xFF, (sequence >>> 8) & 0xFF]);
}


// The packet of a sequenced payload: 01 number(2) delta(1) payload. The C++ layer also writes an owed acknowledgement onto it as 02 number(2)
// after the flags, which the golden vectors check (the acknowledgement is given when it is passed as the last argument).
export function encodeSequenced(sequence: number, delta: number, payload: Uint8Array, acknowledgement?: number): Uint8Array {
    const head: number[] = [sequencedFlag, sequence & 0xFF, (sequence >>> 8) & 0xFF, delta & 0xFF];

    if (acknowledgement !== undefined) {
        head[0] = sequencedFlag | acknowledgesFlag;
        return withHead([...head, acknowledgement & 0xFF, (acknowledgement >>> 8) & 0xFF], payload);
    }

    return withHead(head, payload);
}


function withHead(head: number[], payload: Uint8Array): Uint8Array {
    const packet: Uint8Array = new Uint8Array(head.length + payload.length);
    packet.set(head, 0);
    packet.set(payload, head.length);
    return packet;
}
