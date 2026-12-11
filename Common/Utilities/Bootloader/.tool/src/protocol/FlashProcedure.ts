import { DeviceError, VbootError } from "../util/Errors.ts";
import type { Log } from "../util/Log.ts";
import { byteSource, type BootloaderClient } from "./BootloaderClient.ts";
import { Status, type DeviceInfo } from "./Commands.ts";
import type { CipherId } from "./Bootloader.ts";


export interface FlashOptions {
    start: boolean;
    reset: boolean;
}


export interface FlashSource {
    payload: Uint8Array;
    imageCrc32: number;
    imageSize: number;
    iv: Uint8Array | null;
    cipher: CipherId;
    baseAddress: number | null;
}

// The header that the device keeps at the end of the region: the CRC-32 and the size of the image
const firmwareHeaderSize: number = 8;


function formatAddress(value: number): string {
    return "0x" + value.toString(16).padStart(8, "0");
}


function describeCipher(cipher: CipherId): string {
    if (cipher === "none-or-unknown") {
        return "plain";
    }

    return cipher;
}


function checkCipher(
    deviceCipher: CipherId,
    sourceCipher: CipherId,
    log: Log): void
{
    if (deviceCipher === "none-or-unknown") {
        if (sourceCipher !== "none-or-unknown") {
            log.warn(`the device does not report its cipher; the image is ${describeCipher(sourceCipher)}`);
        }

        return;
    }

    if (deviceCipher !== sourceCipher) {
        throw new VbootError(
            `the device is configured for ${describeCipher(deviceCipher)} but the image is ${describeCipher(sourceCipher)}`);
    }
}


export async function flash(
    client: BootloaderClient,
    source: FlashSource,
    options: FlashOptions,
    log: Log): Promise<void>
{
    const info: DeviceInfo = await client.getInfo();
    log.info(
        `device: region ${formatAddress(info.memoryStart)}, ${info.memorySize} bytes, `
        + `cipher ${describeCipher(info.cipher)}`);

    checkCipher(info.cipher, source.cipher, log);
    if (source.baseAddress !== null && source.baseAddress !== info.memoryStart) {
        throw new VbootError(
            `the image was linked for ${formatAddress(source.baseAddress)}, the device region starts at ${formatAddress(info.memoryStart)}`);
    }

    if (source.imageSize > info.memorySize - firmwareHeaderSize) {
        throw new VbootError(
            `the image is ${source.imageSize} bytes, the device region holds ${info.memorySize - firmwareHeaderSize} bytes plus the firmware header`);
    }

    // The IV has to be in place before the image is erased and written
    if (source.iv !== null) {
        await client.setIv(source.iv);
        log.detail("IV set on the device");
    }

    log.info("erasing the firmware region");
    await client.erase();

    // The image is one upload: the device asks for the parts it wants, and the progress comes from those asks
    await client.upload(byteSource(source.payload), (bytes: number): void => {
        log.progress("writing", bytes, source.payload.length);
    });

    try {
        await client.finalize(source.imageCrc32, source.imageSize);
    } catch (error: unknown) {
        if (error instanceof DeviceError && error.status === Status.ChecksumMismatch) {
            throw new VbootError(
                "the image in flash does not match the package (wrong key or IV on the device?)");
        }

        throw error;
    }

    const valid: boolean = await client.verify();
    if (!valid) {
        throw new VbootError("verify failed: the device does not accept the image in flash");
    }

    log.info("image written and verified");
    if (options.start) {
        await client.start();
        log.info("application started");
    } else if (options.reset) {
        await client.reset();
        log.info("device reset");
    }
}
