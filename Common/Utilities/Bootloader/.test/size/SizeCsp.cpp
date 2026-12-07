#include "SizeLink.h"
#include <array>
#include <cstddef>
#include <span>


// CompactStreamingProtocol<20, 4> alone on the packet link: the protocol with its four callbacks, and the loop. The callbacks are the
// ones of the BLE shape (SizeCspLink), and the program subtracts SizeBaselinePacket, so only the protocol remains.
using SizeProtocol = CompactStreamingProtocol<20, 4>;


SizePacketLink sizeLink;


SizeProtocol sizeProtocol(
	[](std::span<const uint8> data) -> bool {
		return sizeLink.SendPacket(data);
	},
	[](uint8 /*fragmentIndex*/, std::span<const uint8> data) -> bool {
		SizeAccept(data);
		return true;
	},
	[](SizeProtocol::StreamResult result) -> void {
		if (result != SizeProtocol::StreamResult::Success) {
			sizeReceivedBytes = sizeReceivedBytes + 1;
		}
	},
	[]() -> void {
		sizeReceivedBytes = sizeReceivedBytes + 1;
	}
);


void SizeRun() {
	sizeLink.SetReceiveCallback(
		[](std::span<const uint8> data) -> void {
			sizeProtocol.DataReceived(data);
		}
	);

	std::array<uint8, 20> payload{};
	uint64 tick = sizeClock;
	for (std::size_t index = 0; index < payload.size(); index++) {
		payload[index] = static_cast<uint8>(tick + index);
	}

	(void)sizeProtocol.Send(payload);
	for (uint32 round = 0; round < SizeRounds; round++) {
		sizeLink.Process();
		sizeProtocol.Process();
	}
}
