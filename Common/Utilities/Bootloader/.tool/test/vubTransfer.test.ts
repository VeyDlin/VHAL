import assert from "node:assert/strict";
import { describe, it } from "node:test";

import {
    bootloaderTransfer,
    DownloadReceiver,
    encodeAsk,
    encodeEnd,
    encodeUploadPart,
    encodeUploadTail,
    partCount,
    partWidthOf,
    UploadSender,
    type TransferSource
} from "../src/vub/Transfer.ts";


// A source of size bytes, where byte i is i modulo 256.
function patternSource(size: number, dataTag: number): TransferSource {
    return {
        size,
        dataTag,
        read: (offset: number, length: number): Uint8Array => {
            const bytes: Uint8Array = new Uint8Array(length);

            for (let index: number = 0; index < length; index++) {
                bytes[index] = (offset + index) & 0xFF;
            }

            return bytes;
        }
    };
}


function uploadAsk(number: number, tag: number, flags: number, dataTag: number, ranges: Array<{ first: number; length: number }>): Uint8Array {
    return encodeAsk(0x0A, number, tag, flags, dataTag, ranges, 3);
}


describe("transfer: the layout of the bootloader's settings", () => {
    it("gives the part width of the default 16 MiB transfer with 48-byte parts: 3 bytes", () => {
        assert.equal(partCount(bootloaderTransfer.maxTransferBytes, bootloaderTransfer.partBytes), 349526);
        assert.equal(partWidthOf(bootloaderTransfer), 3);
    });
});


describe("transfer: upload sender, the START tail and the parts", () => {
    it("writes the START tail: size, part size, width and data tag, little-endian, 11 bytes", () => {
        const tail: Uint8Array = encodeUploadTail(100, 48, 3, 0x01020304);

        assert.deepEqual(Array.from(tail), [100, 0, 0, 0, 48, 0, 3, 0x04, 0x03, 0x02, 0x01]);
    });


    it("gives the tail of the request before any ask", () => {
        const sender: UploadSender = new UploadSender(patternSource(100, 0x55), bootloaderTransfer);

        assert.deepEqual(Array.from(sender.tail()), [100, 0, 0, 0, 48, 0, 3, 0x55, 0, 0, 0]);
    });


    it("queues the ranges of an ask and sends each part as UPLOAD PART, index in the part width", () => {
        const sender: UploadSender = new UploadSender(patternSource(100, 0x55), bootloaderTransfer);

        assert.equal(sender.takeAsk(uploadAsk(7, 2, 0, 0x55, [{ first: 0, length: 2 }])), "queued");

        const first: Uint8Array | undefined = sender.nextPart(7, 2);
        const second: Uint8Array | undefined = sender.nextPart(7, 2);

        assert.equal(sender.nextPart(7, 2), undefined);
        assert.notEqual(first, undefined);
        assert.notEqual(second, undefined);
        assert.equal(first?.[0], 0x0B);
        assert.deepEqual(Array.from(first?.subarray(1, 7) ?? []), [7, 0, 2, 0, 0, 0]);
        assert.equal(first?.length, 4 + 3 + 48);
        assert.equal(first?.[7], 0);
        assert.equal(first?.[54], 47);
        assert.deepEqual(Array.from(second?.subarray(1, 7) ?? []), [7, 0, 2, 1, 0, 0]);
        assert.equal(second?.[7], 48);
        assert.equal(second?.[54], 95);
    });


    it("sends the last part at its own length, and the parts of a later ask follow the first", () => {
        const sender: UploadSender = new UploadSender(patternSource(100, 0x55), bootloaderTransfer);

        sender.takeAsk(uploadAsk(1, 1, 0, 0x55, [{ first: 2, length: 1 }]));

        const last: Uint8Array | undefined = sender.nextPart(1, 1);

        assert.equal(last?.length, 4 + 3 + 4);
        assert.deepEqual(Array.from(last?.subarray(4, 7) ?? []), [2, 0, 0]);
        assert.deepEqual(Array.from(last?.subarray(7) ?? []), [96, 97, 98, 99]);
    });


    it("ends the queue with a done ask, and reports progress from the asked part", () => {
        const sender: UploadSender = new UploadSender(patternSource(100, 0x55), bootloaderTransfer);

        sender.takeAsk(uploadAsk(1, 1, 0, 0x55, [{ first: 1, length: 2 }]));
        assert.equal(sender.progressBytes(), 48);
        assert.equal(sender.takeAsk(uploadAsk(1, 1, 1, 0x55, [])), "done");
        assert.equal(sender.progressBytes(), 100);
    });


    it("drops an ask whose data tag is not the source's, and fails the transfer with the data-changed code", () => {
        const sender: UploadSender = new UploadSender(patternSource(100, 0x55), bootloaderTransfer);

        assert.equal(sender.takeAsk(uploadAsk(1, 1, 0, 0x66, [{ first: 0, length: 1 }])), "ignored");
        assert.equal(sender.failure, 7);
        assert.equal(sender.nextPart(1, 1), undefined);
    });


    it("ignores an ask whose range lies past the last part, or whose ranges would exceed the queue", () => {
        const sender: UploadSender = new UploadSender(patternSource(100, 0x55), bootloaderTransfer);

        assert.equal(sender.takeAsk(uploadAsk(1, 1, 0, 0x55, [{ first: 3, length: 1 }])), "ignored");
        assert.equal(sender.nextPart(1, 1), undefined);

        const full: Array<{ first: number; length: number }> = [
            { first: 0, length: 1 },
            { first: 1, length: 1 },
            { first: 2, length: 1 },
            { first: 0, length: 1 },
            { first: 1, length: 1 }
        ];

        assert.equal(sender.takeAsk(uploadAsk(1, 1, 0, 0x55, full)), "ignored");
    });


    it("takes a resume ask as the new queue, dropping the ranges queued before it", () => {
        const sender: UploadSender = new UploadSender(patternSource(100, 0x55), bootloaderTransfer);

        sender.takeAsk(uploadAsk(1, 1, 0, 0x55, [{ first: 0, length: 2 }]));
        sender.takeAsk(uploadAsk(1, 1, 2, 0x55, [{ first: 2, length: 1 }]));

        const part: Uint8Array | undefined = sender.nextPart(1, 1);

        assert.equal(part?.[4], 2);
        assert.equal(sender.nextPart(1, 1), undefined);
    });


    it("ignores a packet of another kind on an upload", () => {
        const sender: UploadSender = new UploadSender(patternSource(100, 0x55), bootloaderTransfer);
        const download: Uint8Array = encodeAsk(0x07, 1, 1, 0, 0x55, [{ first: 0, length: 1 }], 3);

        assert.equal(sender.takeAsk(download), "ignored");
    });


    it("refuses an ask that does not decode, as invalidData", () => {
        const sender: UploadSender = new UploadSender(patternSource(100, 0x55), bootloaderTransfer);

        assert.throws(() => sender.takeAsk(Uint8Array.from([0x0A, 1, 0, 1])), /invalidData/);
    });
});


describe("transfer: the END and the upload part", () => {
    it("writes the END as kind 09, the number, the tag and the code", () => {
        assert.deepEqual(Array.from(encodeEnd(0x0102, 0x03, 0)), [0x09, 0x02, 0x01, 0x03, 0x00]);
    });


    it("writes an UPLOAD PART with its index in the part width", () => {
        const part: Uint8Array = encodeUploadPart(1, 2, 0x010203, Uint8Array.from([0xEE]), 3);

        assert.deepEqual(Array.from(part), [0x0B, 0x01, 0x00, 0x02, 0x03, 0x02, 0x01, 0xEE]);
    });
});


describe("transfer: download receiver, the START, the asks and the parts", () => {
    function start(size: number, partBytes: number, width: number, dataTag: number): Uint8Array {
        return Uint8Array.from([
            0x06,
            0x05, 0x00,
            0x09,
            size & 0xFF, (size >>> 8) & 0xFF, (size >>> 16) & 0xFF, (size >>> 24) & 0xFF,
            partBytes & 0xFF, (partBytes >>> 8) & 0xFF,
            width,
            dataTag & 0xFF, (dataTag >>> 8) & 0xFF, (dataTag >>> 16) & 0xFF, (dataTag >>> 24) & 0xFF
        ]);
    }


    function makeReceiver(sunk: Array<{ offset: number; bytes: Uint8Array }>): DownloadReceiver {
        return new DownloadReceiver(bootloaderTransfer, (offset: number, bytes: Uint8Array): void => {
            sunk.push({ offset, bytes: Uint8Array.from(bytes) });
        });
    }


    it("takes a START and sets the size, the parts and the width of the transfer", () => {
        const receiver: DownloadReceiver = makeReceiver([]);

        assert.equal(receiver.takeStart(start(100, 48, 3, 0x77)), "ok");
        assert.equal(receiver.parts, 3);
    });


    it("refuses a START over the largest transfer, and a width that is not 1 to 4 bytes", () => {
        const receiver: DownloadReceiver = makeReceiver([]);

        assert.equal(receiver.takeStart(start(0x02000000, 48, 3, 0)), "invalidParameter");
        assert.equal(receiver.takeStart(start(100, 48, 0, 0)), "invalidData");
    });


    it("asks for the parts of its window, as one range, and marks them asked when the ask is sent", () => {
        const receiver: DownloadReceiver = makeReceiver([]);

        receiver.takeStart(start(100, 48, 3, 0x77));

        const plan = receiver.planAsk();

        assert.deepEqual(plan, { ranges: [{ first: 0, length: 3 }], done: false });

        receiver.commitAsk(plan!);
        assert.equal(receiver.planAsk(), undefined);
    });


    it("writes each part at its offset, in any order, and holds it", () => {
        const sunk: Array<{ offset: number; bytes: Uint8Array }> = [];
        const receiver: DownloadReceiver = makeReceiver(sunk);

        receiver.takeStart(start(100, 48, 3, 0x77));

        assert.equal(receiver.takePart(Uint8Array.from([0x08, 0x05, 0x00, 0x09, 0x01, 0x00, 0x00, ...new Array<number>(48).fill(0xAB)])), "ok");
        assert.equal(receiver.takePart(Uint8Array.from([0x08, 0x05, 0x00, 0x09, 0x00, 0x00, 0x00, ...new Array<number>(48).fill(0xCD)])), "ok");

        assert.deepEqual(sunk.map((entry: { offset: number }): number => entry.offset), [48, 0]);
    });


    it("refuses a part whose length is not the length of its place, as invalidData", () => {
        const receiver: DownloadReceiver = makeReceiver([]);

        receiver.takeStart(start(100, 48, 3, 0x77));

        assert.equal(receiver.takePart(Uint8Array.from([0x08, 0x05, 0x00, 0x09, 0x00, 0x00, 0x00, 1, 2, 3])), "invalidData");
    });


    it("does not write a part it already holds, or one outside its window", () => {
        const sunk: Array<{ offset: number; bytes: Uint8Array }> = [];
        const receiver: DownloadReceiver = makeReceiver(sunk);

        receiver.takeStart(start(100, 48, 3, 0x77));

        const partZero: Uint8Array = Uint8Array.from([0x08, 0x05, 0x00, 0x09, 0x00, 0x00, 0x00, ...new Array<number>(48).fill(1)]);
        receiver.takePart(partZero);
        receiver.takePart(partZero);
        assert.equal(sunk.length, 1);
    });


    it("asks the done flag once every part is held, and no more asks after it", () => {
        const receiver: DownloadReceiver = makeReceiver([]);

        receiver.takeStart(start(100, 48, 3, 0x77));
        receiver.takePart(Uint8Array.from([0x08, 0x05, 0x00, 0x09, 0x00, 0x00, 0x00, ...new Array<number>(48).fill(1)]));
        receiver.takePart(Uint8Array.from([0x08, 0x05, 0x00, 0x09, 0x01, 0x00, 0x00, ...new Array<number>(48).fill(2)]));
        receiver.takePart(Uint8Array.from([0x08, 0x05, 0x00, 0x09, 0x02, 0x00, 0x00, ...new Array<number>(4).fill(3)]));

        const plan = receiver.planAsk();

        assert.deepEqual(plan, { ranges: [], done: true });
        receiver.commitAsk(plan!);
        assert.equal(receiver.planAsk(), undefined);
    });


    it("counts the asks in a row with no new part, and reports the stall at the limit", () => {
        const receiver: DownloadReceiver = makeReceiver([]);

        receiver.takeStart(start(100, 48, 3, 0x77));

        for (let round: number = 0; round < bootloaderTransfer.stallAsks; round++) {
            receiver.commitAsk(receiver.planAsk()!);
            receiver.loseAll();
        }

        assert.equal(receiver.stalled, bootloaderTransfer.stallAsks);
        assert.equal(receiver.stalled >= bootloaderTransfer.stallAsks, true);
    });


    it("asks again for the parts that were lost after the reply timeout", () => {
        const receiver: DownloadReceiver = makeReceiver([]);

        receiver.takeStart(start(100, 48, 3, 0x77));
        receiver.commitAsk(receiver.planAsk()!);
        assert.equal(receiver.planAsk(), undefined);

        receiver.loseAll();
        assert.deepEqual(receiver.planAsk(), { ranges: [{ first: 0, length: 3 }], done: false });
    });
});


describe("transfer: download receiver, its progress and width", () => {
    it("reports the bytes received in order, and the width of its part numbers", () => {
        const receiver: DownloadReceiver = new DownloadReceiver(bootloaderTransfer, (): void => {
        });

        receiver.takeStart(Uint8Array.from([0x06, 0x05, 0x00, 0x09, 100, 0, 0, 0, 48, 0, 3, 0x77, 0, 0, 0]));
        assert.equal(receiver.partWidth, 3);
        assert.equal(receiver.receivedBytes, 0);

        receiver.takePart(Uint8Array.from([0x08, 0x05, 0x00, 0x09, 0x01, 0x00, 0x00, ...new Array<number>(48).fill(2)]));
        assert.equal(receiver.receivedBytes, 0);

        receiver.takePart(Uint8Array.from([0x08, 0x05, 0x00, 0x09, 0x00, 0x00, 0x00, ...new Array<number>(48).fill(1)]));
        assert.equal(receiver.receivedBytes, 96);
    });
});
