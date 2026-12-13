// Configuration (e): a byte-stream link with a one-byte length prefix and the CRC-8 transform that uses the bitwise engine.
#include "SizeWire.h"
#include <Protocols/Vub/Framing/LengthPrefix.h>
#include <Protocols/Vub/Transform/Crc.h>
#include <Protocols/Vub/Stack.h>
#include <Utilities/Checksum/Crc/Preset/Crc8Smbus.h>


using SizeStack = Vub::Stack<+[] {
	return Vub::Builder()
		.Transform<Vub::Crc<Checksum::Crc8Smbus>>()
		.Framing<Vub::LengthPrefix<1>>()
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
