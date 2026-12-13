// Configuration (k): (g) with Vub::KeepAlive below Vub::Reliable and above the transform, with its default times (quiet 1 s, down 3 s).
#include "SizeWire.h"
#include <Protocols/Vub/Framing/Cobs.h>
#include <Protocols/Vub/Layer/KeepAlive.h>
#include <Protocols/Vub/Layer/Reliable.h>
#include <Protocols/Vub/Transform/Crc.h>
#include <Protocols/Vub/Stack.h>
#include <Utilities/Checksum/Crc/Preset/Crc16Modbus.h>


using SizeStack = Vub::Stack<+[] {
	return Vub::Builder()
		.Layer<Vub::Reliable>().Retries(3).Window(4)
		.Layer<Vub::KeepAlive>()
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
	sizeStack.Find<Vub::Reliable>().SetSession(0x1234);
	SizeRunReliable(sizeStack);
}
