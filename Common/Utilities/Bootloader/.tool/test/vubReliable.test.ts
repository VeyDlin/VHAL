import assert from "node:assert/strict";
import { describe, it } from "node:test";

import { bootloaderReliable, SessionlessReliable } from "../src/vub/Reliable.ts";


function bytesOf(values: number[]): Uint8Array {
    return Uint8Array.from(values);
}


interface Harness {
    reliable: SessionlessReliable;
    sent: Uint8Array[];
    delivered: Uint8Array[];
}


function createHarness(): Harness {
    const sent: Uint8Array[] = [];
    const delivered: Uint8Array[] = [];
    const reliable: SessionlessReliable = new SessionlessReliable(
        bootloaderReliable,
        (packet: Uint8Array): void => {
            sent.push(packet);
        },
        (payload: Uint8Array): void => {
            delivered.push(payload);
        }
    );

    return { reliable, sent, delivered };
}


describe("sessionless Reliable, sending", () => {
    it("sends the first packet with flags 01, the number, delta 0 and the payload", () => {
        const harness: Harness = createHarness();
        harness.reliable.setStart(0x1234);
        void harness.reliable.send(bytesOf([0xAA, 0xBB]));
        assert.deepEqual(harness.sent, [bytesOf([0x01, 0x34, 0x12, 0x00, 0xAA, 0xBB])]);
    });

    it("gives the delta from the oldest unsettled number", () => {
        const harness: Harness = createHarness();
        harness.reliable.setStart(10);
        void harness.reliable.send(bytesOf([1]));
        void harness.reliable.send(bytesOf([2]));
        assert.equal(harness.sent[1]?.[3], 1, "the second packet is one past the unsettled first");
    });

    it("wraps the number at 16 bits", () => {
        const harness: Harness = createHarness();
        harness.reliable.setStart(0xFFFF);
        void harness.reliable.send(bytesOf([1]));
        void harness.reliable.send(bytesOf([2]));
        assert.equal(harness.sent[1]?.[1], 0x00);
        assert.equal(harness.sent[1]?.[2], 0x00);
    });

    it("refuses SetStart once a packet was sent", () => {
        const harness: Harness = createHarness();
        void harness.reliable.send(bytesOf([1]));
        assert.throws(() => harness.reliable.setStart(5), /after a packet/);
    });

    it("refuses a payload over the payload size", async () => {
        const harness: Harness = createHarness();
        const tooLong: Uint8Array = new Uint8Array(bootloaderReliable.payloadBytes + 1);
        await assert.rejects(harness.reliable.send(tooLong), /messageTooLong/);
    });

    it("holds the fifth packet until an acknowledgement frees a window slot", () => {
        const harness: Harness = createHarness();
        for (let index: number = 0; index < 5; index++) {
            void harness.reliable.send(bytesOf([index]));
        }

        assert.equal(harness.sent.length, 4, "a window of 4 sends four packets");
        harness.reliable.receive(bytesOf([0x12, 0x00, 0x00]));
        assert.equal(harness.sent.length, 5, "the acknowledgement of number 0 sends the fifth");
    });

    it("resolves a send when the acknowledgement arrives", async () => {
        const harness: Harness = createHarness();
        const outcome: Promise<void> = harness.reliable.send(bytesOf([1]));
        harness.reliable.receive(bytesOf([0x12, 0x00, 0x00]));
        await outcome;
        assert.equal(harness.reliable.pendingCount, 0);
    });

    it("takes an acknowledgement that rides on a packet (flags 03)", async () => {
        const harness: Harness = createHarness();
        const outcome: Promise<void> = harness.reliable.send(bytesOf([1]));
        harness.reliable.receive(bytesOf([0x03, 0x07, 0x00, 0x00, 0x00, 0x00, 0x55]));
        await outcome;
        assert.deepEqual(harness.delivered, [bytesOf([0x55])]);
    });

    it("resends after 200 ms, three times, then gives up at 800 ms", async () => {
        const harness: Harness = createHarness();
        const outcome: Promise<void> = harness.reliable.send(bytesOf([1]));
        harness.reliable.process(0);
        harness.reliable.process(199);
        assert.equal(harness.sent.length, 1, "no resend before the timeout");
        harness.reliable.process(200);
        harness.reliable.process(400);
        harness.reliable.process(600);
        assert.equal(harness.sent.length, 4, "one first send and three resends");
        harness.reliable.process(800);
        await assert.rejects(outcome, /retryExhausted/);
        assert.equal(harness.sent.length, 4, "no send after the give-up");
    });
});


describe("sessionless Reliable, receiving", () => {
    it("passes up a sequenced packet once and owes its acknowledgement", () => {
        const harness: Harness = createHarness();
        harness.reliable.receive(bytesOf([0x01, 0x34, 0x12, 0x00, 0xAA]));
        assert.deepEqual(harness.delivered, [bytesOf([0xAA])]);
        harness.reliable.process(0);
        assert.deepEqual(harness.sent, [bytesOf([0x12, 0x34, 0x12])]);
    });

    it("does not pass up a duplicate, but acknowledges it again", () => {
        const harness: Harness = createHarness();
        harness.reliable.receive(bytesOf([0x01, 0x34, 0x12, 0x00, 0xAA]));
        harness.reliable.receive(bytesOf([0x01, 0x34, 0x12, 0x00, 0xAA]));
        assert.equal(harness.delivered.length, 1);
        harness.reliable.process(0);
        assert.equal(harness.sent.length, 2, "every packet received, the duplicate too, is acknowledged once");
        assert.deepEqual(harness.sent[1], bytesOf([0x12, 0x34, 0x12]));
    });

    it("passes up packets out of order inside the window, and not a copy of one of them", () => {
        const harness: Harness = createHarness();
        harness.reliable.receive(bytesOf([0x01, 0x00, 0x00, 0x00, 0x10]));
        harness.reliable.receive(bytesOf([0x01, 0x02, 0x00, 0x02, 0x12]));
        harness.reliable.receive(bytesOf([0x01, 0x02, 0x00, 0x02, 0x12]));
        harness.reliable.receive(bytesOf([0x01, 0x01, 0x00, 0x01, 0x11]));
        assert.deepEqual(harness.delivered, [bytesOf([0x10]), bytesOf([0x12]), bytesOf([0x11])]);
    });

    it("takes a sender whose base is far behind as a restart, and passes its packet up", () => {
        const harness: Harness = createHarness();
        harness.reliable.receive(bytesOf([0x01, 0x64, 0x00, 0x00, 0x01]));
        harness.reliable.receive(bytesOf([0x01, 0x00, 0x90, 0x00, 0x02]));
        assert.deepEqual(harness.delivered, [bytesOf([0x01]), bytesOf([0x02])]);
    });
});


describe("sessionless Reliable, acknowledgements on sent packets", () => {
    it("writes the owed acknowledgement onto the next sequenced packet, as the C++ layer does (golden record 29)", () => {
        const harness: Harness = createHarness();
        harness.reliable.setStart(0x1234);
        // The device's sequenced packet 6 arrives and is owed an acknowledgement
        harness.reliable.receive(bytesOf([0x01, 0x06, 0x00, 0x00, 0x09]));
        void harness.reliable.send(bytesOf([0x09, 0x04, 0x00, 0x04, 0x00]));
        // The host's packet carries 03 number delta ack, then the payload, and the acknowledgement is not sent again alone
        assert.deepEqual(harness.sent[0], bytesOf([0x03, 0x34, 0x12, 0x00, 0x06, 0x00, 0x09, 0x04, 0x00, 0x04, 0x00]));
        harness.reliable.process(0);
        assert.equal(harness.sent.length, 1);
    });

    it("keeps the acknowledgement alone for a sequenced packet with nothing to send", () => {
        const harness: Harness = createHarness();
        harness.reliable.setStart(0x1234);
        harness.reliable.receive(bytesOf([0x01, 0x06, 0x00, 0x00, 0x09]));
        harness.reliable.process(0);
        assert.deepEqual(harness.sent[0], bytesOf([0x12, 0x06, 0x00]));
    });
});
