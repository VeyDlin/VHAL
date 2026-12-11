import assert from "node:assert/strict";
import { describe, it } from "node:test";

import { BleTransport, bleChunkBytes, type ByteLink } from "../src/transport/ble/BleTransport.ts";
import { SimTransport } from "../src/transport/sim/SimTransport.ts";
import { Log } from "../src/util/Log.ts";
import { concatBytes } from "../src/util/Bytes.ts";


// A BLE link that records the chunks written, and whose writes wait a little, so that the order of the sends is tested
class FakeByteLink implements ByteLink {
    public readonly chunks: Uint8Array[] = [];

    private dataListener: ((data: Uint8Array) => void) | null = null;

    private closedListener: ((reason: string) => void) | null = null;


    public open(): Promise<void> {
        return Promise.resolve();
    }


    public close(): Promise<void> {
        return Promise.resolve();
    }


    public write(chunk: Uint8Array): Promise<void> {
        return new Promise<void>((resolve: () => void): void => {
            setTimeout((): void => {
                this.chunks.push(Uint8Array.from(chunk));
                resolve();
            }, 1);
        });
    }


    public setDataListener(listener: (data: Uint8Array) => void): void {
        this.dataListener = listener;
    }


    public setClosedListener(listener: (reason: string) => void): void {
        this.closedListener = listener;
    }


    public notify(data: Uint8Array): void {
        this.dataListener?.(data);
    }


    public lose(): void {
        this.closedListener?.("link lost");
    }
}


function bytesOf(count: number, seed: number): Uint8Array {
    return Uint8Array.from({ length: count }, (_value: unknown, index: number): number => (index + seed) & 0xFF);
}


describe("BLE transport: the byte stream in chunks", () => {
    it("writes a message in chunks of at most 20 bytes, in order, and the chunks make the message", async () => {
        const link: FakeByteLink = new FakeByteLink();
        const transport: BleTransport = new BleTransport(link);
        const message: Uint8Array = bytesOf(50, 1);
        await transport.send(message);
        assert.deepEqual(link.chunks.map((chunk: Uint8Array): number => chunk.length), [20, 20, 10]);
        assert.deepEqual(concatBytes(link.chunks), message);
        assert.equal(bleChunkBytes, 20);
    });

    it("keeps the order of two sends: the second message starts after the first one's last chunk", async () => {
        const link: FakeByteLink = new FakeByteLink();
        const transport: BleTransport = new BleTransport(link);
        const first: Uint8Array = bytesOf(30, 1);
        const second: Uint8Array = bytesOf(25, 9);
        await Promise.all([transport.send(first), transport.send(second)]);
        assert.deepEqual(concatBytes(link.chunks), concatBytes([first, second]));
    });

    it("passes the notifications up as the bytes that came", () => {
        const link: FakeByteLink = new FakeByteLink();
        const transport: BleTransport = new BleTransport(link);
        const received: Uint8Array[] = [];
        transport.setDataListener((data: Uint8Array): void => {
            received.push(data);
        });
        link.notify(Uint8Array.from([1, 2, 3]));
        link.notify(Uint8Array.from([4]));
        assert.deepEqual(received, [Uint8Array.from([1, 2, 3]), Uint8Array.from([4])]);
    });

    it("reports a lost link to the reset listener", () => {
        const link: FakeByteLink = new FakeByteLink();
        const transport: BleTransport = new BleTransport(link);
        let resets: number = 0;
        transport.setResetListener((): void => {
            resets++;
        });
        link.lose();
        assert.equal(resets, 1);
    });
});


describe("simulator transport: the byte stream over stdin and stdout", () => {
    it("carries the bytes it sends to the process and the bytes the process writes back", async () => {
        // An echo process stands in for the simulator: it writes every byte it reads
        const transport: SimTransport = new SimTransport(
            process.execPath,
            ["-e", "process.stdin.pipe(process.stdout)"],
            new Log("quiet")
        );
        const received: Uint8Array[] = [];
        transport.setDataListener((data: Uint8Array): void => {
            received.push(data);
        });
        await transport.open();
        try {
            const message: Uint8Array = Uint8Array.from([0, 1, 2, 0, 255, 0]);
            await transport.send(message);
            await waitUntil((): boolean => concatBytes(received).length >= message.length);
            assert.deepEqual(concatBytes(received), message);
        } finally {
            await transport.close();
        }
    });
});


async function waitUntil(condition: () => boolean): Promise<void> {
    for (let attempt: number = 0; attempt < 500 && !condition(); attempt++) {
        await new Promise<void>((resolve: () => void): void => {
            setTimeout(resolve, 10);
        });
    }
}
