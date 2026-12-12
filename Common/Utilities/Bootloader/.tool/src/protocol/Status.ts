// The status byte of a reply (ImageCore.h, BootloaderStatus). A VUB reply carries it as the status of its FINAL (Vub/Device.h).


export const Status = {
    Success: 0x00,
    Error: 0x01,
    InvalidCommand: 0x02,
    InvalidParameters: 0x03,
    Busy: 0x04,
    NotReady: 0x05,
    Protected: 0x06,
    CryptoError: 0x07,
    AccessDenied: 0x08,
    EndOfData: 0x09,
    ChecksumMismatch: 0x0A
} as const;


const statusNames: Map<number, string> = buildNameMap(Status);


export function statusName(status: number): string {
    return statusNames.get(status) ?? `Unknown(0x${hexByte(status)})`;
}


function buildNameMap(table: Record<string, number>): Map<number, string> {
    const names: Map<number, string> = new Map<number, string>();

    for (const [name, code] of Object.entries(table)) {
        names.set(code, name);
    }

    return names;
}


function hexByte(value: number): string {
    return value.toString(16).padStart(2, "0");
}
