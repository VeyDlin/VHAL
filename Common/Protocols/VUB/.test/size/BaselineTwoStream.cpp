#include "SizeWire.h"
#include <Protocols/VUB/Framing/Cobs.h>
#include <Protocols/VUB/Stack.h>
#include <Protocols/VUB/Transform/Crc.h>
#include <Utilities/Checksum/CRC/Preset/Crc16Modbus.h>


// The baseline of the Z5 row: two single-link stacks of the same link, transform and framing, each driven by SizeRunStream. The row adds
// the address block, the two ports, the route table and forwarding to these two stacks.

using BaselineStack = VUB::Stack<+[]() {
	return VUB::Builder()
		.Transform<VUB::Crc<Checksum::Crc16Modbus>>()
		.Framing<VUB::Cobs>()
		.Link<SizeStreamLink>()
		.MaxPayload(32)
		.OnReceive<&SizeReceive>()
		.Clock<&SizeClock>();
}>;


void SizeRun() {
	SizeStreamLink first;
	SizeStreamLink second;
	BaselineStack one(first);
	BaselineStack two(second);
	SizeRunStream(one);
	SizeRunStream(two);
}
