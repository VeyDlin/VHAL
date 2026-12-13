// Configuration (i) without sessions: the same stack as ConfigI, with Vub::ReliableOf built Sessionless(). The layer has no sync and no boot
// value, so the application gives it nothing: Send works from construction, and the first packet starts the run at 0.
#include "SizeWire.h"
#include <Protocols/Vub/Framing/Cobs.h>
#include <Protocols/Vub/Layer/Reliable.h>
#include <Protocols/Vub/Transform/Crc.h>
#include <Protocols/Vub/Stack.h>


using SizeStack = Vub::Stack<+[] {
	return Vub::Builder()
		.Layer<Vub::ReliableOf<32, 1>>().Sessionless().Retries(3).Window(1)
		.Transform<Vub::Crc<Checksum::Crc<Checksum::CrcParameters().Width(8).Polynomial(0x07).Initial(0xFF).FinalXor(0x00).Check(0xFB)>>>()
		.Framing<Vub::Cobs>()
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
