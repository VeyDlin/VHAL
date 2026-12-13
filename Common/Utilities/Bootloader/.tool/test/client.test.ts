import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import path from "node:path";
import { describe, it } from "node:test";

import { BootloaderClient } from "../src/protocol/BootloaderClient.ts";
import { BootloaderCommand, Status } from "../src/protocol/Commands.ts";
import { DeviceError, TimeoutError, VbootError } from "../src/util/Errors.ts";
import { fromHex } from "../src/util/Hex.ts";
import { Log } from "../src/util/Log.ts";
import { FakeVubDevice } from "./support/FakeVubDevice.ts";


const pingId: number = 0xF0;


interface GoldenRecord {
    index: number;
    requests: { body?: string } | null;
}


const log: Log = new Log("quiet");


// The GetInfo answer of the C++ device with every option on (golden record 4)
function goldenInfoBody(): Uint8Array {
    const file: { records: GoldenRecord[] } = JSON.parse(
        readFileSync(path.join(import.meta.dirname, "vectors", "bootloader.json"), "utf8")
    );
    const body: string | undefined = file.records[4]?.requests?.body;
    assert.notEqual(body, undefined);
    return fromHex(body ?? "");
}


// The same answer with the optional commands taken away: the device of the default build
function bareInfoBody(): Uint8Array {
    const body: Uint8Array = goldenInfoBody();
    body[19] = 0;
    return body;
}


function patternBytes(count: number): Uint8Array {
    const result: Uint8Array = new Uint8Array(count);

    for (let index: number = 0; index < count; index++) {
        result[index] = (index * 7 + 3) & 0xFF;
    }

    return result;
}


function byteSource(image: Uint8Array): { size: number; dataTag: number; read(offset: number, length: number): Uint8Array } {
    return {
        size: image.length,
        dataTag: 1,
        read: (offset: number, length: number): Uint8Array => image.subarray(offset, offset + length)
    };
}


function clientFor(device: FakeVubDevice): BootloaderClient {
    return new BootloaderClient(device, { log: log });
}


describe("client: opening", () => {
    it("pings the device when it opens, and reads GetInfo with the optional commands it reports", async () => {
        const device: FakeVubDevice = new FakeVubDevice({ infoBody: goldenInfoBody() });
        const client: BootloaderClient = clientFor(device);
        await client.open();
        try {
            const info = await client.getInfo();
            assert.equal(info.memorySize, 0x4000);
            assert.deepEqual(info.optional, { read: true, unlockDevice: true, userData: true });
        } finally {
            await client.close();
        }
    });

    it("refuses a device that gives no VUB answer, and names the old protocol and vboot 1.0.0", async () => {
        const device: FakeVubDevice = new FakeVubDevice({ infoBody: goldenInfoBody(), speaksVub: false });
        const client: BootloaderClient = clientFor(device);
        await assert.rejects(client.open(), (error: unknown): boolean => {
            return error instanceof VbootError
                && /old packet protocol/.test(error.message)
                && /vboot 1\.0\.0/.test(error.message);
        });
        await client.close();
    });
});


describe("client: requests", () => {
    it("sends one request at a time: no request leaves while an earlier one waits for its answer", async () => {
        const device: FakeVubDevice = new FakeVubDevice({ infoBody: goldenInfoBody(), answerDelayMs: 20 });
        const client: BootloaderClient = clientFor(device);
        await client.open();
        try {
            const results = await Promise.all([client.getInfo(), client.getStatus(), client.verify()]);
            assert.equal(results.length, 3);
            assert.equal(device.overlaps, 0);
            assert.deepEqual(device.commandIds, [pingId, 0x02, BootloaderCommand.getStatus, BootloaderCommand.verify]);
        } finally {
            await client.close();
        }
    });

    it("names the command in the TimeoutError when the device does not answer it", async () => {
        const device: FakeVubDevice = new FakeVubDevice({ infoBody: goldenInfoBody(), silent: true });
        const client: BootloaderClient = clientFor(device);
        await client.open();
        try {
            await assert.rejects(client.getInfo(), (error: unknown): boolean => {
                return error instanceof TimeoutError && /GetInfo/.test(error.message);
            });
        } finally {
            await client.close();
        }
    });

    it("reports a device status that is not Success as a DeviceError with the status", async () => {
        const device: FakeVubDevice = new FakeVubDevice({
            infoBody: goldenInfoBody(),
            statuses: new Map<number, number>([[BootloaderCommand.finalize, Status.ChecksumMismatch]])
        });
        const client: BootloaderClient = clientFor(device);
        await client.open();
        try {
            await assert.rejects(client.finalize(0x12345678, 16), (error: unknown): boolean => {
                return error instanceof DeviceError && error.status === Status.ChecksumMismatch;
            });
        } finally {
            await client.close();
        }
    });

    it("reads a verify that answers Error as not valid, and one that answers Success as valid", async () => {
        const invalid: FakeVubDevice = new FakeVubDevice({
            infoBody: goldenInfoBody(),
            statuses: new Map<number, number>([[BootloaderCommand.verify, Status.Error]])
        });
        const invalidClient: BootloaderClient = clientFor(invalid);
        await invalidClient.open();
        try {
            assert.equal(await invalidClient.verify(), false);
        } finally {
            await invalidClient.close();
        }

        const valid: FakeVubDevice = new FakeVubDevice({ infoBody: goldenInfoBody() });
        const validClient: BootloaderClient = clientFor(valid);
        await validClient.open();
        try {
            assert.equal(await validClient.verify(), true);
        } finally {
            await validClient.close();
        }
    });

});


describe("client: the image upload", () => {
    it("sends the image as one upload, and reports its progress from the parts the device asks for", async () => {
        const device: FakeVubDevice = new FakeVubDevice({ infoBody: goldenInfoBody() });
        const client: BootloaderClient = clientFor(device);
        const image: Uint8Array = patternBytes(100);
        const progress: number[] = [];
        await client.open();
        try {
            await client.upload(byteSource(image), (bytes: number): void => {
                progress.push(bytes);
            });
            assert.deepEqual(device.uploaded, image);
            assert.equal(device.uploadEnded, true);
            assert.equal(progress[progress.length - 1], image.length);
            assert.equal(device.commandIds.filter((id: number): boolean => id === BootloaderCommand.upload).length, 1);
        } finally {
            await client.close();
        }
    });
});


describe("client: optional commands", () => {
    it("refuses Read before sending it when the device does not report it", async () => {
        const device: FakeVubDevice = new FakeVubDevice({ infoBody: bareInfoBody() });
        const client: BootloaderClient = clientFor(device);
        await client.open();
        try {
            await assert.rejects(client.readAt(0), (error: unknown): boolean => {
                return error instanceof VbootError && /Read/.test(error.message);
            });
            assert.equal(device.commandIds.includes(BootloaderCommand.read), false);
        } finally {
            await client.close();
        }
    });

    it("answers null for a Read that finds end of data", async () => {
        const device: FakeVubDevice = new FakeVubDevice({
            infoBody: goldenInfoBody(),
            statuses: new Map<number, number>([[BootloaderCommand.read, Status.EndOfData]])
        });
        const client: BootloaderClient = clientFor(device);
        await client.open();
        try {
            assert.equal(await client.readAt(0), null);
        } finally {
            await client.close();
        }
    });

    it("refuses user data over the tail limit before sending it", async () => {
        const device: FakeVubDevice = new FakeVubDevice({ infoBody: goldenInfoBody() });
        const client: BootloaderClient = clientFor(device);
        await client.open();
        try {
            await assert.rejects(client.userDataWrite(1, new Uint8Array(49)), VbootError);
            assert.equal(device.commandIds.includes(BootloaderCommand.userData), false);
        } finally {
            await client.close();
        }
    });

    it("refuses UnlockDevice when the device does not report it", async () => {
        const device: FakeVubDevice = new FakeVubDevice({ infoBody: bareInfoBody() });
        const client: BootloaderClient = clientFor(device);
        await client.open();
        try {
            await assert.rejects(client.unlock(new Uint8Array(16)), VbootError);
            assert.equal(device.commandIds.includes(BootloaderCommand.unlockDevice), false);
        } finally {
            await client.close();
        }
    });
});
