#include "SizeBleAdapter.h"
#include <Protocols/Vub/Framing/Cobs.h>
#include <Protocols/Vub/Layer/Reliable.h>
#include <Protocols/Vub/Link/BleLink.h>
#include <Protocols/Vub/Stack.h>
#include <Protocols/Vub/Transform/Crc.h>
#include <Utilities/Checksum/Crc/Preset/Crc16Modbus.h>
#include <cstddef>


// The baseline of the VUB-over-BLE row: the transport of the stack with nothing above it, over BleLink on the stub adapter, with the same
// sessionless Reliable as the bootloader's chain. The row of SizeFlashVubBle subtracts this program, so the link and the transport cancel.
constexpr std::size_t SizeVubPayloadBytes = 96;


inline uint32 sizeVubNowUs = 0;


inline uint32 SizeVubClockUs() {
	return sizeVubNowUs;
}


inline void SizeVubReceive(const Vub::Meta&, std::span<const uint8>) {
}


SizeBleAdapter sizeBleAdapter;
BleAdapter::CharacteristicStatic<20> sizeBleRx{ BleAdapter::Uuid(0x4243), { .write = true, .writeWithoutResponse = true } };
BleAdapter::CharacteristicStatic<20> sizeBleTx{ BleAdapter::Uuid(0x4244), { .notify = true } };
using SizeBleLinkType = Vub::BleLink<128, 128>;
SizeBleLinkType sizeBleLink(sizeBleAdapter, sizeBleRx, sizeBleTx);
using SizeVubTransport = Vub::Stack<+[]() {
	return Vub::Builder()
		.SendQueue(4)
		.Layer<Vub::ReliableOf<SizeVubPayloadBytes, 4>>().Sessionless().Retries(3).TimeoutMs(200).Window(4)
		.Transform<Vub::Crc<Checksum::Crc16Modbus>>()
		.Framing<Vub::Cobs>()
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
