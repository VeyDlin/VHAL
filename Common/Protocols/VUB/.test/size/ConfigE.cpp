// Configuration (e): a byte-stream link with a one-byte length prefix and the CRC-8 transform that uses the bitwise engine.
#include "SizeWire.h"
#include <Protocols/VUB/Framing/LengthPrefix.h>
#include <Protocols/VUB/Transform/Crc.h>
#include <Protocols/VUB/Stack.h>
#include <Utilities/Checksum/CRC/Preset/Crc8Smbus.h>


using SizeStack = VUB::Stack<+[] {
	return VUB::Builder()
		.Transform<VUB::Crc<Checksum::Crc8Smbus>>()
		.Framing<VUB::LengthPrefix<1>>()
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
