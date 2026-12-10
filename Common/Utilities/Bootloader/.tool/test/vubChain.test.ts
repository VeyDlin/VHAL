import assert from "node:assert/strict";
import { describe, it } from "node:test";

import { cobsDecode, cobsEncode } from "../src/vub/Cobs.ts";
import { crc16ModbusBytes } from "../src/vub/Crc16.ts";
import { Chain, bootloaderChain, encodeFrame, type RequestCommand, type RequestOutcome } from "../src/vub/Chain.ts";
import { bootloaderReliable, SessionlessReliable } from "../src/vub/Reliable.ts";
import { bootloaderTransfer, decodeAsk, encodeAsk, partWidthOf, type TransferSource } from "../src/vub/Transfer.ts";


// The bootloader's commands as the chain sees them (Vub/Commands.h): the ids and the reply deadlines of DescribeBootloader.
const getInfo: RequestCommand = { id: 0x02, replyTimeoutMs: 1000, interim: false, transfer: "none" };
const erase: RequestCommand = { id: 0x10, replyTimeoutMs: 3000, interim: true, transfer: "none" };
const upload: RequestCommand = { id: 0x11, replyTimeoutMs: 1000, interim: false, transfer: "upload" };
const read: RequestCommand = { id: 0x12, replyTimeoutMs: 1000, interim: false, transfer: "download" };
const reset: RequestCommand = { id: 0x21, replyTimeoutMs: 1000, interim: false, transfer: "none" };
const unknown: RequestCommand = { id: 0x77, replyTimeoutMs: 1000, interim: false, transfer: "none" };
const width: number = partWidthOf(bootloaderTransfer);


// The frames of a byte stream, each one decoded to its packet, with the CRC checked. A frame that is broken is dropped.
function packetsOf(bytes: Uint8Array[]): Uint8Array[] {
    const packets: Uint8Array[] = [];

    for (const frame of bytes) {
        const body: Uint8Array = frame.subarray(0, frame.length - 1);
        const decoded: Uint8Array = cobsDecode(body);
        const payload: Uint8Array = decoded.subarray(0, decoded.length - 2);
        const check: Uint8Array = crc16ModbusBytes(payload);

        if (check[0] === decoded[decoded.length - 2] && check[1] === decoded[decoded.length - 1]) {
            packets.push(payload);
        }
    }

    return packets;
}


// The bootloader's side of the chain, for the tests: it answers the commands the tests use, and it writes an upload's parts in order and
// asks for the next ones, as the device's sink does. A download sends its START and serves the parts that are asked for.
class FakeDevice {
    public readonly reliable: SessionlessReliable;

    public readonly frames: Uint8Array[] = [];

    public uploaded: Uint8Array = new Uint8Array(0);

    public uploadedEnded: boolean = false;

    private readonly data: Uint8Array;

    private nowMs: number = 0;

    private upload: { number: number; tag: number; size: number; partBytes: number; dataTag: number; next: number; parts: number; askedMs: number } | undefined;

    private download: { number: number; tag: number; data: Uint8Array; dataTag: number } | undefined;


    constructor(data: Uint8Array) {
        this.data = data;
        this.reliable = new SessionlessReliable(
            bootloaderReliable,
            (packet: Uint8Array): void => {
                this.frames.push(encodeFrame(packet));
            },
            (payload: Uint8Array): void => {
                this.dispatch(payload);
            }
        );
    }


    public process(nowMs: number): void {
        this.nowMs = nowMs;
        this.reliable.process(nowMs);

        if (this.upload !== undefined && !this.uploadedEnded && nowMs - this.upload.askedMs >= 200) {
            this.askUpload();
        }
    }


    private dispatch(payload: Uint8Array): void {
        const kind: number | undefined = payload[0];

        if (kind === 0x01) {
            this.request(payload);
        } else if (kind === 0x0B) {
            this.uploadPart(payload);
        } else if (kind === 0x09) {
            this.end();
        } else if (kind === 0x07 && this.download !== undefined) {
            this.serve(payload);
        }
    }


    private request(payload: Uint8Array): void {
        const id: number = payload[1] ?? 0;
        const number: number = (payload[2] ?? 0) | ((payload[3] ?? 0) << 8);
        const tag: number = payload[4] ?? 0;
        const body: Uint8Array = payload.subarray(5);

        if (id === 0xF0) {
            this.reliable.send(Uint8Array.from([0x03, payload[2] ?? 0, payload[3] ?? 0, tag, 0x00, 0x00, ...body])).catch((): void => {
            });
            return;
        }

        if (id === 0x02) {
            this.final(number, tag, 0x00, 0x00, Uint8Array.from([1, 2, 3]));
            return;
        }

        if (id === 0x10) {
            this.reliable.send(Uint8Array.from([0x02, payload[2] ?? 0, payload[3] ?? 0, tag, 0x01, 0x04])).catch((): void => {
            });
            this.final(number, tag, 0x00, 0x00, new Uint8Array(0));
            return;
        }

        if (id === 0x21) {
            this.final(number, tag, 0x04, 0x00, new Uint8Array(0));
            return;
        }

        if (id === 0x11) {
            this.startUpload(number, tag, body);
            return;
        }

        if (id === 0x12) {
            this.startRead(number, tag, body);
            return;
        }

        this.final(number, tag, 0x02, 0x00, new Uint8Array(0));
    }


    private final(number: number, tag: number, code: number, status: number, body: Uint8Array): void {
        const packet: Uint8Array = code === 0x00
            ? Uint8Array.from([0x03, number & 0xFF, (number >>> 8) & 0xFF, tag, code, status, ...body])
            : Uint8Array.from([0x03, number & 0xFF, (number >>> 8) & 0xFF, tag, code]);
        this.reliable.send(packet).catch((): void => {
        });
    }


    private startUpload(number: number, tag: number, tail: Uint8Array): void {
        const size: number = readLe(tail, 0, 4);
        const partBytes: number = readLe(tail, 4, 2);
        const dataTag: number = readLe(tail, 7, 4);
        const parts: number = Math.ceil(size / partBytes);
        this.uploaded = new Uint8Array(size);
        this.upload = { number, tag, size, partBytes, dataTag, next: 0, parts, askedMs: this.nowMs };
        this.askUpload();
    }


    private askUpload(): void {
        const upload = this.upload;

        if (upload === undefined) {
            return;
        }

        const count: number = Math.min(4, upload.parts - upload.next);
        const ranges: Array<{ first: number; length: number }> = count > 0 ? [{ first: upload.next, length: count }] : [];
        const flags: number = upload.next === upload.parts ? 0x01 : 0x00;
        this.reliable.send(encodeAsk(0x0A, upload.number, upload.tag, flags, upload.dataTag, ranges, width)).catch((): void => {
        });
        upload.askedMs = this.nowMs;
    }


    private uploadPart(payload: Uint8Array): void {
        const upload = this.upload;

        if (upload === undefined) {
            return;
        }

        if (payload.length <= 4 + width) {
            return;
        }

        const index: number = readLe(payload, 4, width);

        if (index !== upload.next) {
            return;
        }

        this.uploaded.set(payload.subarray(4 + width), index * upload.partBytes);
        upload.next++;
        this.askUpload();
    }


    private end(): void {
        const upload = this.upload;

        if (upload === undefined || upload.next !== upload.parts) {
            return;
        }

        this.uploadedEnded = true;
        this.final(upload.number, upload.tag, 0x00, 0x00, new Uint8Array(0));
    }


    private startRead(number: number, tag: number, body: Uint8Array): void {
        const offset: number = readLe(body, 0, 4);
        const size: number = readLe(body, 4, 4);
        const data: Uint8Array = this.data.subarray(offset, offset + size);
        this.download = { number, tag, data, dataTag: 0x31 };
        const start: Uint8Array = Uint8Array.from([
            0x06, number & 0xFF, (number >>> 8) & 0xFF, tag,
            size & 0xFF, (size >>> 8) & 0xFF, (size >>> 16) & 0xFF, (size >>> 24) & 0xFF,
            48, 0, width,
            0x31, 0, 0, 0
        ]);
        this.reliable.send(start).catch((): void => {
        });
    }


    private serve(payload: Uint8Array): void {
        const download = this.download;

        if (download === undefined) {
            return;
        }

        const ask = decodeAsk(payload, width);

        if (ask === undefined) {
            return;
        }

        if ((payload[4] ?? 0) & 0x01) {
            this.final(download.number, download.tag, 0x00, 0x00, new Uint8Array(0));
            return;
        }

        for (const range of ask.ranges) {
            for (let index: number = range.first; index < range.first + range.length; index++) {
                const bytes: Uint8Array = download.data.subarray(index * 48, Math.min(download.data.length, index * 48 + 48));
                const packet: Uint8Array = new Uint8Array(4 + width + bytes.length);
                packet[0] = 0x08;
                packet[1] = download.number & 0xFF;
                packet[2] = (download.number >>> 8) & 0xFF;
                packet[3] = download.tag;
                packet[4] = index & 0xFF;
                packet[5] = (index >>> 8) & 0xFF;
                packet[6] = (index >>> 16) & 0xFF;
                packet.set(bytes, 4 + width);
                this.reliable.sendUnsequenced(packet);
            }
        }
    }
}


function readLe(bytes: Uint8Array, at: number, count: number): number {
    let value: number = 0;

    for (let byte: number = 0; byte < count; byte++) {
        value += (bytes[at + byte] ?? 0) * 2 ** (8 * byte);
    }

    return value;
}


// The loopback of the two sides. Each side's frames are delivered to the other at the next step, and the frames can be dropped by a rule.
class Loopback {
    public nowMs: number = 0;

    public readonly device: FakeDevice;

    public readonly host: Chain;

    private hostFrames: Uint8Array[] = [];

    private hostCount: number = 0;

    private deviceCount: number = 0;

    private readonly dropHost: (count: number) => boolean;

    private readonly dropDevice: (count: number) => boolean;


    constructor(data: Uint8Array, dropHost: (count: number) => boolean, dropDevice: (count: number) => boolean) {
        this.dropHost = dropHost;
        this.dropDevice = dropDevice;
        this.device = new FakeDevice(data);
        this.host = new Chain(bootloaderChain, (frame: Uint8Array): void => {
            this.hostFrames.push(frame);
        }, (): number => this.nowMs);
        this.host.setStart(0x1234);
    }


    public step(): void {
        this.nowMs += 5;
        this.host.process(this.nowMs);
        this.device.process(this.nowMs);

        const toDevice: Uint8Array[] = this.hostFrames.splice(0);
        const toHost: Uint8Array[] = this.device.frames.splice(0);

        for (const frame of toDevice) {
            this.hostCount++;

            if (!this.dropHost(this.hostCount)) {
                this.feedDevice(frame);
            }
        }

        for (const frame of toHost) {
            this.deviceCount++;

            if (!this.dropDevice(this.deviceCount)) {
                this.host.feed(frame);
            }
        }
    }


    // Runs the loopback until done holds or the clock reaches limitMs. Each step lets the promises settle, since their callbacks run as tasks.
    public async runUntil(done: () => boolean, limitMs: number): Promise<void> {
        while (!done() && this.nowMs < limitMs) {
            this.step();
            await new Promise<void>((resolve: () => void): void => {
                setImmediate(resolve);
            });
        }
    }


    private feedDevice(frame: Uint8Array): void {
        for (const packet of packetsOf([frame])) {
            this.device.reliable.receive(packet);
        }
    }
}


function noLoss(): boolean {
    return false;
}


function pattern(size: number): Uint8Array {
    const bytes: Uint8Array = new Uint8Array(size);

    for (let index: number = 0; index < size; index++) {
        bytes[index] = (index * 7 + 3) & 0xFF;
    }

    return bytes;
}


function sourceOf(bytes: Uint8Array, dataTag: number): TransferSource {
    return {
        size: bytes.length,
        dataTag,
        read: (offset: number, length: number): Uint8Array => bytes.slice(offset, offset + length)
    };
}


describe("chain: requests over the frames", () => {
    it("answers a ping with its padding, and measures the round trip", async () => {
        const loop: Loopback = new Loopback(new Uint8Array(0), noLoss, noLoss);
        const ping: Promise<{ result: string; roundTripUs: number }> = loop.host.ping(3);
        let outcome: { result: string; roundTripUs: number } | undefined;
        void ping.then((value: { result: string; roundTripUs: number }): void => {
            outcome = value;
        });

        await loop.runUntil((): boolean => outcome !== undefined, 5000);

        assert.equal(outcome?.result, "ok");
        assert.equal((outcome?.roundTripUs ?? -1) >= 0, true);
    });


    it("settles a request with the status and the body of its final", async () => {
        const loop: Loopback = new Loopback(new Uint8Array(0), noLoss, noLoss);
        let outcome: RequestOutcome | undefined;
        void loop.host.request(getInfo, new Uint8Array(0)).then((value: RequestOutcome): void => {
            outcome = value;
        });

        await loop.runUntil((): boolean => outcome !== undefined, 5000);

        assert.equal(outcome?.result, "ok");
        assert.equal(outcome?.status, 0);
        assert.deepEqual(Array.from(outcome?.body ?? []), [1, 2, 3]);
    });


    it("settles a refused request with its refusal code, as a result", async () => {
        const loop: Loopback = new Loopback(new Uint8Array(0), noLoss, noLoss);
        const results: string[] = [];
        void loop.host.request(reset, new Uint8Array(0)).then((value: RequestOutcome): void => {
            results.push(value.result);
        });
        void loop.host.request(unknown, new Uint8Array(0)).then((value: RequestOutcome): void => {
            results.push(value.result);
        });

        await loop.runUntil((): boolean => results.length === 2, 5000);

        assert.deepEqual(results.sort(), ["busy", "notSupported"]);
    });


    it("reports the interim of an erase to the caller, with its index and status", async () => {
        const loop: Loopback = new Loopback(new Uint8Array(0), noLoss, noLoss);
        const interims: Array<{ index: number; status: number }> = [];
        let outcome: RequestOutcome | undefined;
        void loop.host.request(erase, new Uint8Array(0), (index: number, status: number): void => {
            interims.push({ index, status });
        }).then((value: RequestOutcome): void => {
            outcome = value;
        });

        await loop.runUntil((): boolean => outcome !== undefined, 5000);

        assert.deepEqual(interims, [{ index: 1, status: 4 }]);
        assert.equal(outcome?.result, "ok");
    });


    it("refuses a fifth open request as busy, and holds no slot for it", async () => {
        const loop: Loopback = new Loopback(new Uint8Array(0), noLoss, (): boolean => true);
        const pending: Array<Promise<RequestOutcome>> = [];

        for (let index: number = 0; index < bootloaderChain.openRequests; index++) {
            pending.push(loop.host.request(getInfo, new Uint8Array(0)));
        }

        const fifth: RequestOutcome = await loop.host.request(getInfo, new Uint8Array(0));

        assert.equal(fifth.result, "busy");
        assert.equal(loop.host.openCount, bootloaderChain.openRequests);
    });


    it("ends a request whose device never answers with a timeout at its reply deadline", async () => {
        const loop: Loopback = new Loopback(new Uint8Array(0), noLoss, (): boolean => true);
        let outcome: RequestOutcome | undefined;
        void loop.host.request(getInfo, new Uint8Array(0)).then((value: RequestOutcome): void => {
            outcome = value;
        });

        await loop.runUntil((): boolean => outcome !== undefined, 5000);

        assert.equal(outcome?.result, "timeout");
        assert.equal(loop.host.openCount, 0);
        assert.equal(loop.nowMs >= 1000, true);
    });


    it("drops a frame whose CRC is wrong, and takes the same frame once it is right", async () => {
        const loop: Loopback = new Loopback(new Uint8Array(0), noLoss, (): boolean => true);
        const results: string[] = [];
        void loop.host.request(getInfo, new Uint8Array(0)).then((value: RequestOutcome): void => {
            results.push(value.result);
        });
        loop.step();

        const sequenced: Uint8Array = Uint8Array.from([0x01, 0x34, 0x12, 0x00, 0x03, 0x01, 0x00, 0x01, 0x00, 0x00]);
        const good: Uint8Array = encodeFrame(sequenced);
        const crc: Uint8Array = crc16ModbusBytes(sequenced);
        const broken: Uint8Array = cobsEncode(Uint8Array.from([...sequenced, (crc[0] ?? 0) ^ 0x01, crc[1] ?? 0]));

        loop.host.feed(broken);
        await new Promise<void>((resolve: () => void): void => {
            setImmediate(resolve);
        });
        assert.deepEqual(results, []);

        loop.host.feed(good);
        await new Promise<void>((resolve: () => void): void => {
            setImmediate(resolve);
        });
        assert.deepEqual(results, ["ok"]);
    });
});


describe("chain: uploads", () => {
    it("uploads the source as one transfer: the device asks, takes the parts in order, and ends with its final", async () => {
        const bytes: Uint8Array = pattern(200);
        const loop: Loopback = new Loopback(new Uint8Array(0), noLoss, noLoss);
        const progress: number[] = [];
        let outcome: RequestOutcome | undefined;
        void loop.host.upload(upload, new Uint8Array(0), sourceOf(bytes, 0x42), (value: number): void => {
            progress.push(value);
        }).then((value: RequestOutcome): void => {
            outcome = value;
        });

        await loop.runUntil((): boolean => outcome !== undefined, 20000);

        assert.equal(outcome?.result, "ok");
        assert.deepEqual(loop.device.uploaded, bytes);
        assert.equal(loop.device.uploadedEnded, true);
        assert.equal(progress.length > 0, true);
        assert.equal(progress[progress.length - 1], 200);
    });


    it("completes an upload when a third of the frames of the host are lost", async () => {
        const bytes: Uint8Array = pattern(300);
        const loop: Loopback = new Loopback(new Uint8Array(0), (count: number): boolean => count % 3 === 0, noLoss);
        let outcome: RequestOutcome | undefined;
        void loop.host.upload(upload, new Uint8Array(0), sourceOf(bytes, 0x42)).then((value: RequestOutcome): void => {
            outcome = value;
        });

        await loop.runUntil((): boolean => outcome !== undefined, 60000);

        assert.equal(outcome?.result, "ok");
        assert.deepEqual(loop.device.uploaded, bytes);
    });
});


describe("chain: downloads", () => {
    it("reads the bytes of a download into the sink, and ends with the device's final", async () => {
        const data: Uint8Array = pattern(200);
        const loop: Loopback = new Loopback(data, noLoss, noLoss);
        const received: Uint8Array = new Uint8Array(100);
        let outcome: RequestOutcome | undefined;
        void loop.host.download(read, Uint8Array.from([0, 0, 0, 0, 100, 0, 0, 0]), (offset: number, bytes: Uint8Array): void => {
            received.set(bytes, offset);
        }).then((value: RequestOutcome): void => {
            outcome = value;
        });

        await loop.runUntil((): boolean => outcome !== undefined, 20000);

        assert.equal(outcome?.result, "ok");
        assert.deepEqual(received, data.subarray(0, 100));
    });


    it("reads a download when parts are lost, by asking for them again", async () => {
        const data: Uint8Array = pattern(200);
        const loop: Loopback = new Loopback(data, noLoss, (count: number): boolean => count % 4 === 1);
        const received: Uint8Array = new Uint8Array(200);
        let outcome: RequestOutcome | undefined;
        void loop.host.download(read, Uint8Array.from([0, 0, 0, 0, 200, 0, 0, 0]), (offset: number, bytes: Uint8Array): void => {
            received.set(bytes, offset);
        }).then((value: RequestOutcome): void => {
            outcome = value;
        });

        await loop.runUntil((): boolean => outcome !== undefined, 60000);

        assert.equal(outcome?.result, "ok");
        assert.deepEqual(received, data);
    });
});


