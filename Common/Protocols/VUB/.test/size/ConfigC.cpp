// Configuration (c): (b) with the CRC-16/MODBUS transform on the default engine, which is the bitwise one.
#include "SizeWire.h"
#include <Protocols/VUB/Framing/Cobs.h>
#include <Protocols/VUB/Transform/Crc.h>
#include <Protocols/VUB/Stack.h>
#include <Utilities/Checksum/CRC/Preset/Crc16Modbus.h>


using SizeStack = VUB::Stack<+[] {
	return VUB::Builder()
		.Transform<VUB::Crc<Checksum::Crc16Modbus>>()
		.Framing<VUB::Cobs>()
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
