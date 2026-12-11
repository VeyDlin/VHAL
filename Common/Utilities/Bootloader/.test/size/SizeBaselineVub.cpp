#include "SizeLink.h"
#include <Protocols/VUB/Framing/Cobs.h>
#include <Protocols/VUB/Layer/Reliable.h>
#include <Protocols/VUB/Stack.h>
#include <Protocols/VUB/Transform/Crc.h>
#include <Utilities/Checksum/CRC/Preset/Crc16Modbus.h>
#include <cstddef>


// The baseline of the VUB row: the transport of the stack with nothing above it, so the stub link, the sessionless Reliable, the CRC-16 and
// COBS are in the program and the Requests layer and the bootloader are not. The VUB row subtracts this program.
constexpr std::size_t SizeVubPayloadBytes = 96;


inline uint32 sizeVubNowUs = 0;


inline uint32 SizeVubClockUs() {
	return sizeVubNowUs;
}


inline void SizeVubReceive(const VUB::Meta&, std::span<const uint8>) {
}


SizeStreamLink sizeStreamLink;
using SizeVubTransport = VUB::Stack<+[]() {
	return VUB::Builder()
		.SendQueue(4)
		.Layer<VUB::ReliableOf<SizeVubPayloadBytes, 4>>().Sessionless().Retries(3).TimeoutMs(200).Window(4)
		.Transform<VUB::Crc<Checksum::Crc16Modbus>>()
		.Framing<VUB::Cobs>()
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
