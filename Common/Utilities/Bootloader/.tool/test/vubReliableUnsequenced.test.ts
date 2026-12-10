import assert from "node:assert/strict";
import { describe, it } from "node:test";

import { VbootError } from "../src/util/Errors.ts";
import { bootloaderReliable, SessionlessReliable } from "../src/vub/Reliable.ts";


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


describe("sessionless Reliable, unsequenced packets", () => {
    it("sends a payload with no sequence at once: flags 00, then the payload, not kept", () => {
        const harness: Harness = createHarness();

        harness.reliable.sendUnsequenced(Uint8Array.from([0x0B, 0x01]));

        assert.deepEqual(harness.sent, [Uint8Array.from([0x00, 0x0B, 0x01])]);
        assert.equal(harness.reliable.pendingCount, 0);

        harness.reliable.process(10_000);
        assert.equal(harness.sent.length, 1);
    });


    it("carries an owed acknowledgement on it: flags 02, the number, then the payload, and owes nothing after", () => {
        const harness: Harness = createHarness();

        harness.reliable.receive(Uint8Array.from([0x01, 0x34, 0x12, 0x00, 0xAA]));
        harness.reliable.sendUnsequenced(Uint8Array.from([0x11]));

        assert.deepEqual(harness.sent, [Uint8Array.from([0x02, 0x34, 0x12, 0x11])]);

        harness.reliable.process(0);
        assert.equal(harness.sent.length, 1);
    });


    it("refuses a payload over the payload size, with messageTooLong", () => {
        const harness: Harness = createHarness();

        assert.throws(() => harness.reliable.sendUnsequenced(new Uint8Array(97)), VbootError);
        assert.equal(harness.sent.length, 0);
    });


    it("passes up the payload of a packet with no sequence, and owes no acknowledgement", () => {
        const harness: Harness = createHarness();

        harness.reliable.receive(Uint8Array.from([0x00, 0x55, 0x66]));

        assert.deepEqual(harness.delivered, [Uint8Array.from([0x55, 0x66])]);

        harness.reliable.process(0);
        assert.equal(harness.sent.length, 0);
    });


    it("takes the acknowledgement that rides on a packet with no sequence (flags 02)", async () => {
        const harness: Harness = createHarness();
        const outcome: Promise<void> = harness.reliable.send(Uint8Array.from([1]));

        harness.reliable.receive(Uint8Array.from([0x02, 0x00, 0x00, 0x77]));
        await outcome;

        assert.equal(harness.reliable.pendingCount, 0);
        assert.deepEqual(harness.delivered, [Uint8Array.from([0x77])]);
    });
});
