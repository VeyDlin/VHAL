#include "SizeBleAdapter.h"
#include <Protocols/VUB/Framing/Cobs.h>
#include <Protocols/VUB/Layer/Reliable.h>
#include <Protocols/VUB/Link/BleLink.h>
#include <Protocols/VUB/Stack.h>
#include <Protocols/VUB/Transform/Crc.h>
#include <Utilities/Checksum/CRC/Preset/Crc16Modbus.h>
#include <cstddef>


// The baseline of the VUB-over-BLE row: the transport of the stack with nothing above it, over BleLink on the stub adapter, with the same
// sessionless Reliable as the bootloader's chain. The row of SizeFlashVubBle subtracts this program, so the link and the transport cancel.
constexpr std::size_t SizeVubPayloadBytes = 96;


inline uint32 sizeVubNowUs = 0;


inline uint32 SizeVubClockUs() {
	return sizeVubNowUs;
}


inline void SizeVubReceive(const VUB::Meta&, std::span<const uint8>) {
}


SizeBleAdapter sizeBleAdapter;
BLEAdapter::CharacteristicStatic<20> sizeBleRx{ BLEAdapter::Uuid(0x4243), { .write = true, .writeWithoutResponse = true } };
BLEAdapter::CharacteristicStatic<20> sizeBleTx{ BLEAdapter::Uuid(0x4244), { .notify = true } };
using SizeBleLinkType = VUB::BleLink<128, 128>;
SizeBleLinkType sizeBleLink(sizeBleAdapter, sizeBleRx, sizeBleTx);
using SizeVubTransport = VUB::Stack<+[]() {
	return VUB::Builder()
		.SendQueue(4)
		.Layer<VUB::ReliableOf<SizeVubPayloadBytes, 4>>().Sessionless().Retries(3).TimeoutMs(200).Window(4)
		.Transform<VUB::Crc<Checksum::Crc16Modbus>>()
		.Framing<VUB::Cobs>()
		.Link<SizeBleLinkType>()
		.MaxPayload(SizeVubPayloadBytes)
		.ReceiveRing(1024)
		.OnReceive<&SizeVubReceive>()
		.Clock<&SizeVubClockUs>();
}>;
SizeVubTransport sizeVubTransport(sizeBleLink);


void SizeRun() {
	SizeRound(sizeVubTransport);
}
