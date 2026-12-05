// Configuration (i) without sessions: the same stack as ConfigI, with VUB::ReliableOf built Sessionless(). The layer has no sync and no boot
// value, so the application gives it nothing: Send works from construction, and the first packet starts the run at 0.
#include "SizeWire.h"
#include <Protocols/VUB/Framing/Cobs.h>
#include <Protocols/VUB/Layer/Reliable.h>
#include <Protocols/VUB/Transform/Crc.h>
#include <Protocols/VUB/Stack.h>


using SizeStack = VUB::Stack<+[] {
	return VUB::Builder()
		.Layer<VUB::ReliableOf<32, 1>>().Sessionless().Retries(3).Window(1)
		.Transform<VUB::Crc<Checksum::Crc<Checksum::CrcParameters().Width(8).Polynomial(0x07).Initial(0xFF).FinalXor(0x00).Check(0xFB)>>>()
		.Framing<VUB::Cobs>()
		.Link<SizeStreamLink>()
		.MaxPayload(32)
		.OnReceive<&SizeReceive>()
		.Clock<&SizeClock>();
}>;


SizeStreamLink sizeLink;
SizeStack sizeStack(sizeLink);


void SizeRun() {
	SizeRunReliable(sizeStack);
}
