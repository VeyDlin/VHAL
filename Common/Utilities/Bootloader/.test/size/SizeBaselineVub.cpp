#include "SizeLink.h"
#include <Protocols/Vub/Framing/Cobs.h>
#include <Protocols/Vub/Layer/Reliable.h>
#include <Protocols/Vub/Stack.h>
#include <Protocols/Vub/Transform/Crc.h>
#include <Utilities/Checksum/Crc/Preset/Crc16Modbus.h>
#include <cstddef>


// The baseline of the VUB row: the transport of the stack with nothing above it, so the stub link, the sessionless Reliable, the CRC-16 and
// COBS are in the program and the Requests layer and the bootloader are not. The VUB row subtracts this program.
constexpr std::size_t SizeVubPayloadBytes = 96;


inline uint32 sizeVubNowUs = 0;


inline uint32 SizeVubClockUs() {
	return sizeVubNowUs;
}


inline void SizeVubReceive(const Vub::Meta&, std::span<const uint8>) {
}


SizeStreamLink sizeStreamLink;
using SizeVubTransport = Vub::Stack<+[]() {
	return Vub::Builder()
		.SendQueue(4)
		.Layer<Vub::ReliableOf<SizeVubPayloadBytes, 4>>().Sessionless().Retries(3).TimeoutMs(200).Window(4)
		.Transform<Vub::Crc<Checksum::Crc16Modbus>>()
		.Framing<Vub::Cobs>()
		.Link<SizeStreamLink>()
		.MaxPayload(SizeVubPayloadBytes)
		.ReceiveRing(1024)
		.OnReceive<&SizeVubReceive>()
		.Clock<&SizeVubClockUs>();
}>;
SizeVubTransport sizeVubTransport(sizeStreamLink);


void SizeRun() {
	SizeRound(sizeVubTransport);
}
