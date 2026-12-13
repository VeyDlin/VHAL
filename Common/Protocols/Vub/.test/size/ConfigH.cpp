// Configuration (h): (g) with the in-order option of Vub::Reliable: Retries 3, Window 4, the default timeout.
#include "SizeWire.h"
#include <Protocols/Vub/Framing/Cobs.h>
#include <Protocols/Vub/Layer/Reliable.h>
#include <Protocols/Vub/Transform/Crc.h>
#include <Protocols/Vub/Stack.h>
#include <Utilities/Checksum/Crc/Preset/Crc16Modbus.h>


using SizeStack = Vub::Stack<+[] {
	return Vub::Builder()
		.Layer<Vub::ReliableOf<32, 4, true>>().Retries(3).Window(4)
		.Transform<Vub::Crc<Checksum::Crc16Modbus>>()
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
	sizeStack.Find<Vub::ReliableOf<32, 4, true>>().SetSession(0x1234);
	SizeRunReliable(sizeStack);
}
