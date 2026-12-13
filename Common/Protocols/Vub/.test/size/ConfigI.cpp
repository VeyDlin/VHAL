// Configuration (i): the bootloader's wire properties as a VUB stack. COBS framing, the CRC-8 with
// polynomial 0x07 and initial value 0xFF (the bootloader's CRC) on the bitwise engine, Vub::ReliableOf with a window of 1 and 3 retries.
#include "SizeWire.h"
#include <Protocols/Vub/Framing/Cobs.h>
#include <Protocols/Vub/Layer/Reliable.h>
#include <Protocols/Vub/Transform/Crc.h>
#include <Protocols/Vub/Stack.h>


using SizeStack = Vub::Stack<+[] {
	return Vub::Builder()
		.Layer<Vub::ReliableOf<32, 1>>().Retries(3).Window(1)
		.Transform<Vub::Crc<Checksum::Crc<Checksum::CrcParameters().Width(8).Polynomial(0x07).Initial(0xFF).FinalXor(0x00).Check(0xFB)>>>()
		.Framing<Vub::Cobs>()
		.Link<SizeStreamLink>()
		.MaxPayload(32)
		.OnReceive<&SizeReceive>()
		.Clock<&SizeClock>();
}>;


SizeStreamLink sizeLink;
SizeStack sizeStack(sizeLink);


// The application gives the reliable layer its boot value once, before the first send: until then Send returns noInit and nothing is sent.
void SizeRun() {
	sizeStack.Find<Vub::ReliableOf<32, 1>>().SetSession(0x1234);
	SizeRunReliable(sizeStack);
}
