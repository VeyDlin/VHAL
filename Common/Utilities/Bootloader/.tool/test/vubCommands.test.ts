import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import path from "node:path";
import { describe, it } from "node:test";

import {
    BootloaderCommand,
    commands,
    decodeInfoReply,
    decodeStatusReply,
    encodeFinalize,
    encodeInitializationVector,
    encodeRead,
    encodeUnlock,
    encodeUserDataRead,
    encodeUserDataWrite,
    maxTailBytes
} from "../src/protocol/Commands.ts";
import { VbootError } from "../src/util/Errors.ts";
import { fromHex, toHex } from "../src/util/Hex.ts";


interface GoldenRecord {
    index: number;
    requests: { body?: string } | null;
}


// The GetInfo answer of the C++ device with every option on (golden record 4: the FINAL of GetInfo, status 0, and its body)
function goldenBody(index: number): Uint8Array {
    const file: { records: GoldenRecord[] } = JSON.parse(
        readFileSync(path.join(import.meta.dirname, "vectors", "bootloader.json"), "utf8")
    );
    const record: GoldenRecord | undefined = file.records[index];
    assert.ok(record !== undefined && record.requests !== null && record.requests.body !== undefined);
    return fromHex(record.requests.body);
}


describe("VUB command table", () => {
    it("gives the ids of Vub/Commands.h, which keep their values on the wire", () => {
        assert.equal(BootloaderCommand.getInfo, 0x02);
        assert.equal(BootloaderCommand.erase, 0x10);
        assert.equal(BootloaderCommand.upload, 0x11);
        assert.equal(BootloaderCommand.read, 0x12);
        assert.equal(BootloaderCommand.verify, 0x13);
        assert.equal(BootloaderCommand.finalize, 0x14);
        assert.equal(BootloaderCommand.setInitializationVector, 0x18);
        assert.equal(BootloaderCommand.start, 0x20);
        assert.equal(BootloaderCommand.reset, 0x21);
        assert.equal(BootloaderCommand.getStatus, 0x30);
        assert.equal(BootloaderCommand.unlockDevice, 0x40);
        assert.equal(BootloaderCommand.userData, 0x50);
    });

    it("gives the reply deadlines of DescribeBootloader, and an interim only for erase", () => {
        assert.deepEqual(commands.erase, { id: 0x10, replyTimeoutMs: 3000, interim: true, transfer: "none" });
        assert.deepEqual(commands.upload, { id: 0x11, replyTimeoutMs: 1000, interim: false, transfer: "upload" });
        assert.deepEqual(commands.read, { id: 0x12, replyTimeoutMs: 1000, interim: false, transfer: "download" });
        assert.equal(commands.unlockDevice.replyTimeoutMs, 60000);
        assert.equal(commands.getInfo.interim, false);
    });
});


describe("GetInfo reply", () => {
    it("decodes the GetInfo answer of the C++ device, with the three optional commands", () => {
        const info = decodeInfoReply(goldenBody(4));
        assert.equal(info.bootloaderVersion, 0x10000n);
        assert.equal(info.memoryStart, 0x08000000);
        assert.equal(info.memorySize, 0x4000);
        assert.equal(info.protectionLevel, 0);
        assert.equal(info.accessDenied, false);
        assert.equal(info.cipher, "none-or-unknown");
        assert.deepEqual(info.optional, { read: true, unlockDevice: true, userData: true });
    });

    it("reads the cipher and the optional bits of a device that has none", () => {
        const body: Uint8Array = Uint8Array.from([
            0x01, 0, 0, 0, 0, 0, 0, 0,
            0x00, 0x00, 0x00, 0x08,
            0x00, 0x00, 0x04, 0x00,
            0xFF, 0x01, 0x03, 0x00
        ]);
        const info = decodeInfoReply(body);
        assert.equal(info.cipher, "aes-ctr");
        assert.equal(info.protectionLevel, 0xFF);
        assert.equal(info.accessDenied, true);
        assert.deepEqual(info.optional, { read: false, unlockDevice: false, userData: false });
    });

    it("refuses a reply that is short, and a cipher id that the tool does not know", () => {
        assert.throws((): void => {
            decodeInfoReply(new Uint8Array(19));
        }, VbootError);
        const body: Uint8Array = goldenBody(4).slice();
        body[18] = 9;
        assert.throws((): void => {
            decodeInfoReply(body);
        }, VbootError);
    });
});


describe("GetStatus reply", () => {
    it("reads the state, skips the three reserved bytes and reads the bytes received", () => {
        const status = decodeStatusReply(Uint8Array.from([0x02, 0xAA, 0xAA, 0xAA, 0x10, 0x00, 0x00, 0x00]));
        assert.deepEqual(status, { state: 2, bytesReceived: 16 });
    });
});


describe("command bodies", () => {
    it("writes Finalize as the CRC-32 and the size, little-endian", () => {
        assert.equal(toHex(encodeFinalize(0x11223344, 0x00000100)), "4433221100010000");
    });

    it("writes Read as the offset and the size", () => {
        assert.equal(toHex(encodeRead(0x240, 0x1000)), "4002000000100000");
    });

    it("writes SetInitializationVector as the sixteen bytes of the vector", () => {
        const iv: Uint8Array = Uint8Array.from(Array.from({ length: 16 }, (_value: unknown, index: number): number => index));
        assert.equal(toHex(encodeInitializationVector(iv)), toHex(iv));
        assert.throws((): void => {
            encodeInitializationVector(new Uint8Array(15));
        }, VbootError);
    });

    it("writes UnlockDevice as the password tail, and refuses one over the tail limit", () => {
        assert.equal(toHex(encodeUnlock(Uint8Array.from([1, 2, 3]))), "010203");
        assert.throws((): void => {
            encodeUnlock(new Uint8Array(maxTailBytes + 1));
        }, VbootError);
    });

    it("writes UserData as the operation, the type and the data", () => {
        assert.equal(toHex(encodeUserDataRead(5)), "0005");
        assert.equal(toHex(encodeUserDataWrite(5, Uint8Array.from([0xAA, 0xBB]))), "0105aabb");
        assert.throws((): void => {
            encodeUserDataWrite(5, new Uint8Array(maxTailBytes + 1));
        }, VbootError);
    });
});
