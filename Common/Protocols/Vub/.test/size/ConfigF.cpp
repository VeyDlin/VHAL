// Configuration (f): a byte-stream link with gap framing (default gap) and the CRC-16/MODBUS transform that uses the table engine.
#include "SizeWire.h"
#include <Protocols/Vub/Framing/Gap.h>
#include <Protocols/Vub/Transform/Crc.h>
#include <Protocols/Vub/Stack.h>
#include <Utilities/Checksum/Crc/Engine/CrcTable.h>
#include <Utilities/Checksum/Crc/Preset/Crc16Modbus.h>


using SizeStack = Vub::Stack<+[] {
	return Vub::Builder()
		.Transform<Vub::Crc<Checksum::Crc16Modbus::With<Checksum::CrcTable>>>()
		.Framing<Vub::Gap>()
		.Link<SizeStreamLink>()
		.MaxPayload(32)
		.OnReceive<&SizeReceive>()
		.Clock<&SizeClock>();
}>;


SizeStreamLink sizeLink;
SizeStack sizeStack(sizeLink);


void SizeRun() {
	SizeRunStream(sizeStack);
}
