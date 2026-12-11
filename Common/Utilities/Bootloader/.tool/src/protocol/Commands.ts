// The commands of the bootloader on VUB Requests: the ids, the reply deadlines and the bodies. The C++ side is Common/Utilities/Bootloader/Vub/
// Commands.h (the ids, the BodyOf layouts and DescribeBootloader for the deadlines). The bodies are little-endian, and a reply carries the
// status of the command as the status byte of its FINAL (Vub/Device.h).


import { BodyReader, BodyWriter } from "../vub/Body.ts";
import type { RequestCommand } from "../vub/Chain.ts";
import { VbootError } from "../util/Errors.ts";
import type { CipherId } from "./Bootloader.ts";


// The ids of the commands (Vub/Commands.h, BootloaderCommand). The value is the id on the wire. The built-in ping of VUB has no entry here.
export const BootloaderCommand = {
    getInfo: 0x02,
    erase: 0x10,
    upload: 0x11,
    read: 0x12,
    verify: 0x13,
    finalize: 0x14,
    setInitializationVector: 0x18,
    start: 0x20,
    reset: 0x21,
    getStatus: 0x30,
    unlockDevice: 0x40,
    userData: 0x50
} as const;


// The reply deadlines of DescribeBootloader (Vub/Commands.h): an erase answers with interims, which re-arm its deadline; the upload and the
// read keep their deadline while the parts go out (see Chain.ts). The optional commands have a deadline of their own.
function command(id: number, replyTimeoutMs: number, interim: boolean, transfer: RequestCommand["transfer"]): RequestCommand {
    return { id, replyTimeoutMs, interim, transfer };
}


export const commands = {
    getInfo: command(BootloaderCommand.getInfo, 1000, false, "none"),
    erase: command(BootloaderCommand.erase, 3000, true, "none"),
    upload: command(BootloaderCommand.upload, 1000, false, "upload"),
    read: command(BootloaderCommand.read, 1000, false, "download"),
    verify: command(BootloaderCommand.verify, 3000, false, "none"),
    finalize: command(BootloaderCommand.finalize, 3000, false, "none"),
    setInitializationVector: command(BootloaderCommand.setInitializationVector, 1000, false, "none"),
    start: command(BootloaderCommand.start, 1000, false, "none"),
    reset: command(BootloaderCommand.reset, 1000, false, "none"),
    getStatus: command(BootloaderCommand.getStatus, 1000, false, "none"),
    unlockDevice: command(BootloaderCommand.unlockDevice, 60000, false, "none"),
    userData: command(BootloaderCommand.userData, 3000, false, "none")
};


// The bits of the commands field of GetInfo (Vub/Commands.h, OptionalCommandBits): one bit for each optional command the device has.
export const optionalCommandBits = {
    read: 0x01,
    unlockDevice: 0x02,
    userData: 0x04
} as const;


// The status byte of a reply (ImageCore.h, BootloaderStatus). The values are the packet protocol's too, so Bootloader.ts names them.
export { Status, statusName } from "./Bootloader.ts";


// The largest tail that a body carries: the password of UnlockDevice and the data of UserData (Vub/Commands.h, TailMaxBytes).
export const maxTailBytes: number = 48;

// The minimum length of a password that the device accepts (Vub/Commands.h, UnlockDevice).
export const minPasswordBytes: number = 16;

const vectorBytes: number = 16;

// The cipher ids of GetInfo, in order (Vub/Commands.h: 0 none or unknown, 1 AES-ECB, 2 AES-CBC, 3 AES-CTR; the key size is not reported)
const cipherIds: readonly CipherId[] = ["none-or-unknown", "aes-ecb", "aes-cbc", "aes-ctr"];


export interface OptionalCommands {
    read: boolean;
    unlockDevice: boolean;
    userData: boolean;
}


// The reply of GetInfo: the bootloader version, the flash region, the read-out protection, the access and the cipher, and the optional
// commands the device has.
export interface DeviceInfo {
    bootloaderVersion: bigint;
    memoryStart: number;
    memorySize: number;
    protectionLevel: number;
    accessDenied: boolean;
    cipher: CipherId;
    optional: OptionalCommands;
}


// The reply of GetStatus: the state of the device (0 idle, 2 processing) and the bytes received for the current image.
export interface DeviceStatus {
    state: number;
    bytesReceived: number;
}


export function decodeInfoReply(body: Uint8Array): DeviceInfo {
    const reader: BodyReader = new BodyReader(body);
    const bootloaderVersion: bigint = reader.u64();
    const memoryStart: number = reader.u32();
    const memorySize: number = reader.u32();
    const protectionLevel: number = reader.u8();
    const accessDenied: number = reader.u8();
    const cipherId: number = reader.u8();
    const commandBits: number = reader.u8();
    const cipher: CipherId | undefined = cipherIds[cipherId];

    if (cipher === undefined) {
        throw new VbootError(`GetInfo reports cipher id ${cipherId}, which this tool does not know`);
    }

    return {
        bootloaderVersion: bootloaderVersion,
        memoryStart: memoryStart,
        memorySize: memorySize,
        protectionLevel: protectionLevel,
        accessDenied: accessDenied !== 0,
        cipher: cipher,
        optional: {
            read: (commandBits & optionalCommandBits.read) !== 0,
            unlockDevice: (commandBits & optionalCommandBits.unlockDevice) !== 0,
            userData: (commandBits & optionalCommandBits.userData) !== 0
        }
    };
}


export function decodeStatusReply(body: Uint8Array): DeviceStatus {
    const reader: BodyReader = new BodyReader(body);
    const state: number = reader.u8();
    reader.take(3);
    const bytesReceived: number = reader.u32();

    return { state: state, bytesReceived: bytesReceived };
}


// Finalize: the CRC-32 and the size of the plaintext image.
export function encodeFinalize(crc32: number, size: number): Uint8Array {
    return new BodyWriter().u32(crc32).u32(size).finish();
}


// Read: the offset of the image and the number of bytes to read from it.
export function encodeRead(offset: number, size: number): Uint8Array {
    return new BodyWriter().u32(offset).u32(size).finish();
}


// SetInitializationVector: the vector of the next image, sixteen bytes.
export function encodeInitializationVector(vector: Uint8Array): Uint8Array {
    if (vector.length !== vectorBytes) {
        throw new VbootError(`the initialization vector must be ${vectorBytes} bytes, got ${vector.length}`);
    }

    return new BodyWriter().bytes(vector).finish();
}


// UnlockDevice: the password, which is the tail of the body.
export function encodeUnlock(password: Uint8Array): Uint8Array {
    if (password.length > maxTailBytes) {
        throw new VbootError(`the password is ${password.length} bytes, the device takes at most ${maxTailBytes}`);
    }

    return new BodyWriter().bytes(password).finish();
}


// UserData, read: operation 0 and the data type.
export function encodeUserDataRead(dataType: number): Uint8Array {
    return new BodyWriter().u8(0).u8(dataType).finish();
}


// UserData, write: operation 1, the data type, and the data as the tail.
export function encodeUserDataWrite(dataType: number, data: Uint8Array): Uint8Array {
    if (data.length > maxTailBytes) {
        throw new VbootError(`user data is ${data.length} bytes, the device takes at most ${maxTailBytes}`);
    }

    return new BodyWriter().u8(1).u8(dataType).bytes(data).finish();
}
