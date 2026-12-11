import type { Transport } from "../transport/Transport.ts";
import { Chain, bootloaderChain, type PingOutcome, type RequestCommand, type RequestOutcome } from "../vub/Chain.ts";
import type { TransferSource } from "../vub/Transfer.ts";
import { DeviceError, TimeoutError, VbootError } from "../util/Errors.ts";
import type { Log } from "../util/Log.ts";
import {
    commands,
    decodeInfoReply,
    decodeStatusReply,
    type DeviceInfo,
    type DeviceStatus,
    encodeFinalize,
    encodeInitializationVector,
    encodeRead,
    encodeUnlock,
    encodeUserDataRead,
    encodeUserDataWrite,
    maxTailBytes,
    minPasswordBytes,
    Status,
    statusName
} from "./Commands.ts";


export interface ClientOptions {
    log: Log;
}


// The period of the timers of the chain, in milliseconds: the Reliable resends and the reply deadlines are checked this often
const tickMs: number = 5;

// The bytes of a read that the client asks for at once; the device answers with at most what it has
const readChunkBytes: number = 4096;


type ProgressHandler = (bytes: number) => void;


// The source of an image: its bytes, read at any offset. The data tag is fixed for the image.
export function byteSource(image: Uint8Array): TransferSource {
    return {
        size: image.length,
        dataTag: 1,
        read: (offset: number, length: number): Uint8Array => image.subarray(offset, offset + length)
    };
}


// The bootloader's client: the commands of Vub/Commands.h, one at a time, over the VUB chain on the transport. The chain is driven by a
// timer, so the Reliable resends and the reply deadlines run while the client waits.
export class BootloaderClient {
    private readonly transport: Transport;

    private readonly log: Log;

    private readonly chain: Chain;

    private ticker: ReturnType<typeof setInterval> | null = null;

    private queue: Promise<void> = Promise.resolve();

    private info: DeviceInfo | null = null;

    private transportFailure: string | null = null;

    private receivedBytes: number = 0;


    constructor(transport: Transport, options: ClientOptions) {
        this.transport = transport;
        this.log = options.log;
        this.chain = new Chain(bootloaderChain, (frame: Uint8Array): void => {
            this.writeFrame(frame);
        }, (): number => performance.now());
    }


    // Opens the transport and checks that the device speaks VUB: a device that gives no VUB answer to the ping runs the old packet protocol
    // (or is not a bootloader), and the tool says so.
    public async open(): Promise<void> {
        await this.transport.open();
        this.transport.setDataListener((data: Uint8Array): void => {
            this.receivedBytes += data.length;
            this.chain.feed(data);
        });
        // A reset of the link means the bytes of a frame were lost: the partial frame is dropped, and the Reliable resends the packet
        this.transport.setResetListener((): void => {
            this.chain.dropPartialFrame();
            this.log.detail("transport reset: a partial frame was dropped");
        });
        this.ticker = setInterval((): void => {
            this.tick();
        }, tickMs);

        const outcome: PingOutcome = await this.serialize((): Promise<PingOutcome> => {
            this.tick();
            return this.chain.ping(0);
        });

        if (outcome.result !== "ok") {
            const detail: string = this.receivedBytes > 0
                ? "it answers with bytes that are not VUB"
                : "it gives no VUB answer";
            throw new VbootError(
                `the device runs the old packet protocol: ${detail} to the ping. `
                + "vboot 1.0.0 is the last version that speaks the old protocol; use it for this device"
            );
        }
    }


    public async close(): Promise<void> {
        if (this.ticker !== null) {
            clearInterval(this.ticker);
            this.ticker = null;
        }

        await this.transport.close();
    }


    public async ping(): Promise<void> {
        const outcome: PingOutcome = await this.serialize((): Promise<PingOutcome> => {
            this.tick();
            return this.chain.ping(0);
        });

        if (outcome.result !== "ok") {
            throw new VbootError(`the device does not answer the ping (${outcome.result})`);
        }
    }


    public async getInfo(): Promise<DeviceInfo> {
        const outcome: RequestOutcome = await this.command("GetInfo", commands.getInfo);
        const info: DeviceInfo = decodeInfoReply(outcome.body);
        this.info = info;
        return info;
    }


    public async getStatus(): Promise<DeviceStatus> {
        const outcome: RequestOutcome = await this.command("GetStatus", commands.getStatus);
        this.expectSuccess("GetStatus", commands.getStatus, outcome);
        return decodeStatusReply(outcome.body);
    }


    // Erase holds its request until the erase is done: the device sends an interim while it runs, which the log shows in verbose mode
    public async erase(): Promise<void> {
        const outcome: RequestOutcome = await this.command(
            "Erase",
            commands.erase,
            (index: number, status: number): void => {
                this.log.detail(`erase in progress (interim ${index}, status ${statusName(status)})`);
            }
        );
        this.expectSuccess("Erase", commands.erase, outcome);
    }


    public async setIv(iv: Uint8Array): Promise<void> {
        const body: Uint8Array = encodeInitializationVector(iv);
        const outcome: RequestOutcome = await this.command("SetInitializationVector", commands.setInitializationVector, undefined, body);
        this.expectSuccess("SetInitializationVector", commands.setInitializationVector, outcome);
    }


    // The image as one upload: the device asks for the parts it wants, and progress is reported from those asks
    public async upload(source: TransferSource, onProgress?: ProgressHandler): Promise<void> {
        const outcome: RequestOutcome = await this.serialize((): Promise<RequestOutcome> => {
            this.tick();
            return this.chain.upload(commands.upload, new Uint8Array(0), source, onProgress);
        });
        this.settle("Upload", outcome);
        this.expectSuccess("Upload", commands.upload, outcome);
    }


    // Finalize checks the image in flash against the CRC-32 and the size of the package
    public async finalize(crc32: number, size: number): Promise<void> {
        const outcome: RequestOutcome = await this.command("Finalize", commands.finalize, undefined, encodeFinalize(crc32, size));
        this.expectSuccess("Finalize", commands.finalize, outcome);
    }


    // Verify answers Success when the image in flash is valid; any other status is not valid
    public async verify(): Promise<boolean> {
        const outcome: RequestOutcome = await this.command("Verify", commands.verify);
        return outcome.status === Status.Success;
    }


    public async start(): Promise<void> {
        await this.jumpingCommand("Start", commands.start);
    }


    public async reset(): Promise<void> {
        await this.jumpingCommand("Reset", commands.reset);
    }


    public async unlock(password: Uint8Array): Promise<void> {
        if (password.length < minPasswordBytes || password.length > maxTailBytes) {
            throw new VbootError(`the password must be ${minPasswordBytes} to ${maxTailBytes} bytes, got ${password.length}`);
        }

        await this.requireOptional("UnlockDevice", "unlockDevice");
        const outcome: RequestOutcome = await this.command("UnlockDevice", commands.unlockDevice, undefined, encodeUnlock(password));
        this.expectSuccess("UnlockDevice", commands.unlockDevice, outcome);
    }


    public async userDataRead(dataType: number): Promise<Uint8Array> {
        await this.requireOptional("UserData", "userData");
        const outcome: RequestOutcome = await this.command("UserData", commands.userData, undefined, encodeUserDataRead(dataType));
        this.expectSuccess("UserData", commands.userData, outcome);
        return outcome.body;
    }


    public async userDataWrite(dataType: number, data: Uint8Array): Promise<void> {
        const body: Uint8Array = encodeUserDataWrite(dataType, data);
        await this.requireOptional("UserData", "userData");
        const outcome: RequestOutcome = await this.command("UserData", commands.userData, undefined, body);
        this.expectSuccess("UserData", commands.userData, outcome);
    }


    // Reads the written image from an offset: the device answers with at most readChunkBytes bytes, and null at the end of the data
    public async readAt(offset: number): Promise<Uint8Array | null> {
        await this.requireOptional("Read", "read");
        const received: Uint8Array = new Uint8Array(readChunkBytes);
        let end: number = 0;
        const outcome: RequestOutcome = await this.serialize((): Promise<RequestOutcome> => {
            this.tick();
            return this.chain.download(commands.read, encodeRead(offset, readChunkBytes), (partOffset: number, bytes: Uint8Array): void => {
                if (partOffset + bytes.length <= received.length) {
                    received.set(bytes, partOffset);
                    end = Math.max(end, partOffset + bytes.length);
                }
            });
        });
        this.settle("Read", outcome);

        if (outcome.status === Status.EndOfData) {
            return null;
        }

        this.expectSuccess("Read", commands.read, outcome);
        return received.slice(0, end);
    }


    private async jumpingCommand(name: string, command: RequestCommand): Promise<void> {
        // The device answers Start and Reset and then jumps, so a lost answer may come from a device that already left the bootloader
        const outcome: RequestOutcome = await this.command(name, command);
        if (outcome.result === "timeout") {
            throw new TimeoutError(`${name} gave no answer; the device may already have started the application or rebooted`);
        }

        this.expectSuccess(name, command, outcome);
    }


    private async requireOptional(name: string, key: "read" | "unlockDevice" | "userData"): Promise<void> {
        const info: DeviceInfo = this.info ?? await this.getInfo();

        if (!info.optional[key]) {
            throw new VbootError(`the device has no ${name} command (its bootloader is built without it)`);
        }
    }


    // A request with a body, or with none, serialized with the others
    private command(
        name: string,
        command: RequestCommand,
        onInterim?: (index: number, status: number) => void,
        body: Uint8Array = new Uint8Array(0)): Promise<RequestOutcome>
    {
        return this.serialize(async (): Promise<RequestOutcome> => {
            this.tick();
            const outcome: RequestOutcome = await this.chain.request(command, body, onInterim);
            return this.settle(name, outcome);
        });
    }


    // Refused and timed-out requests are errors of the layer, not of the device; a request that the device answered is settled by its status
    private settle(name: string, outcome: RequestOutcome): RequestOutcome {
        if (outcome.result === "timeout") {
            throw new TimeoutError(`no reply to ${name} within its deadline${this.transportNote()}`);
        }

        if (outcome.result !== "ok") {
            throw new VbootError(`${name} was refused by the device's requests layer: ${outcome.result}`);
        }

        return outcome;
    }


    private expectSuccess(name: string, command: RequestCommand, outcome: RequestOutcome): void {
        if (outcome.status !== Status.Success) {
            throw new DeviceError(command.id, outcome.status, `${name} failed: ${statusName(outcome.status)}`);
        }
    }


    private transportNote(): string {
        return this.transportFailure === null ? "" : ` (the transport failed: ${this.transportFailure})`;
    }


    private tick(): void {
        this.chain.process(performance.now());
    }


    private writeFrame(frame: Uint8Array): void {
        this.transport.send(frame).catch((error: unknown): void => {
            this.transportFailure = error instanceof Error ? error.message : String(error);
            this.log.detail(`frame not delivered: ${this.transportFailure}`);
        });
    }


    private serialize<T>(task: () => Promise<T>): Promise<T> {
        const result: Promise<T> = this.queue.then(task);
        this.queue = result.then((): void => undefined, (): void => undefined);
        return result;
    }
}
