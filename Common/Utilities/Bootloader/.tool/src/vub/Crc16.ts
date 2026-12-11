// CRC-16/MODBUS, the transform of the bootloader's VUB stack: Checksum::Crc16Modbus (Utilities/Checksum/CRC/Preset/Crc16Modbus.h) with the
// byte order of VUB::Crc, low byte first (Protocols/VUB/Transform/Crc.h). The CRC covers the whole packet the transform receives.


const polynomialReflected: number = 0xA001;
const initialValue: number = 0xFFFF;


const crcTable: Uint16Array = buildCrcTable();


function buildCrcTable(): Uint16Array {
    const table: Uint16Array = new Uint16Array(256);

    for (let index: number = 0; index < 256; index++) {
        let value: number = index;

        for (let bit: number = 0; bit < 8; bit++) {
            value = (value & 1) !== 0 ? (polynomialReflected ^ (value >>> 1)) : (value >>> 1);
        }

        table[index] = value;
    }

    return table;
}


// The CRC of data, as the value the stack computes: reflected input and output, no final XOR.
export function crc16Modbus(data: Uint8Array): number {
    let crc: number = initialValue;

    for (const byte of data) {
        crc = (crc >>> 8) ^ (crcTable[(crc ^ byte) & 0xFF] ?? 0);
    }

    return crc & 0xFFFF;
}


// The two bytes that the CRC takes on the wire: low byte first.
export function crc16ModbusBytes(data: Uint8Array): Uint8Array {
    const crc: number = crc16Modbus(data);
    return Uint8Array.from([crc & 0xFF, (crc >>> 8) & 0xFF]);
}
