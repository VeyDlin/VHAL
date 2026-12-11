#include "SizeBleAdapter.h"
#include "SizeDevice.h"
#include <Protocols/VUB/Framing/Cobs.h>
#include <Protocols/VUB/Layer/Reliable.h>
#include <Protocols/VUB/Link/BleLink.h>
#include <Protocols/VUB/Requests.h>
#include <Protocols/VUB/Stack.h>
#include <Protocols/VUB/Transform/Crc.h>
#include <Utilities/Bootloader/Vub/Commands.h>
#include <Utilities/Bootloader/Vub/Device.h>
#include <Utilities/Checksum/CRC/Preset/Crc16Modbus.h>
#include <cstddef>


// FLASHBootloader over VUB over BleLink with the default options and the sessionless chain of the bootloader: Read, UnlockDevice and
// UserData are off, and the device has one ticket. The chain is the one the BLE class of the bootloader builds (BLEVubCommunication) on
// the nRF8001 and on the ESP32 alike. The objects are static, as a device of a firmware is. The row subtracts SizeBaselineVubBle, the same
// transport over the same link, so only the Requests layer and the bootloader are counted.
using namespace VubBootloader;


constexpr std::size_t SizeVubPayloadBytes = 96;


inline uint32 sizeVubNowUs = 0;


inline uint32 SizeVubClockUs() {
	return sizeVubNowUs;
}


inline void SizeVubReceive(const VUB::Meta&, std::span<const uint8>) {
}


AFLASH sizeFlash;
SizeDevice<FLASHBootloader<>> sizeFlashCore(sizeFlash, SizeMemoryStart, SizeMemorySize);
using SizeVubDevice = VubBootloader::Device<SizeDevice<FLASHBootloader<>>, sizeFlashCore, DefaultOptions>;
SizeBleAdapter sizeBleAdapter;
BLEAdapter::CharacteristicStatic<20> sizeBleRx{ BLEAdapter::Uuid(0x4243), { .write = true, .writeWithoutResponse = true } };
BLEAdapter::CharacteristicStatic<20> sizeBleTx{ BLEAdapter::Uuid(0x4244), { .notify = true } };
using SizeBleLinkType = VUB::BleLink<128, 128>;
SizeBleLinkType sizeBleLink(sizeBleAdapter, sizeBleRx, sizeBleTx);
using SizeVubStack = VUB::Stack<+[]() {
	return VUB::Builder()
		.SendQueue(4)
		.Layer<VUB::Requests<BootloaderCommandsOf<DefaultOptions>, DeviceHandlersOf<SizeDevice<FLASHBootloader<>>, sizeFlashCore, DefaultOptions>>>().Tickets(DefaultOptions.tickets).AnswerPing(16).Transfers(1).PartBytes(TransferPartBytes)
		.Layer<VUB::ReliableOf<SizeVubPayloadBytes, 4>>().Sessionless().Retries(3).TimeoutMs(200).Window(4)
		.Transform<VUB::Crc<Checksum::Crc16Modbus>>()
		.Framing<VUB::Cobs>()
		.Link<SizeBleLinkType>()
		.MaxPayload(SizeVubPayloadBytes)
		.ReceiveRing(1024)
		.OnReceive<&SizeVubReceive>()
		.Clock<&SizeVubClockUs>();
}>;
SizeVubStack sizeVubStack(sizeBleLink);


void SizeRun() {
	for (uint32 round = 0; round < SizeRounds; round++) {
		sizeVubStack.Process();
		SizeVubDevice::Process(round);
	}
}
