#include "SizeBleAdapter.h"
#include "SizeDevice.h"
#include <Protocols/Vub/Framing/Cobs.h>
#include <Protocols/Vub/Layer/Reliable.h>
#include <Protocols/Vub/Link/BleLink.h>
#include <Protocols/Vub/Requests.h>
#include <Protocols/Vub/Stack.h>
#include <Protocols/Vub/Transform/Crc.h>
#include <Utilities/Bootloader/Vub/Commands.h>
#include <Utilities/Bootloader/Vub/Device.h>
#include <Utilities/Checksum/Crc/Preset/Crc16Modbus.h>
#include <cstddef>


// FlashBootloader over VUB over BleLink with the default options and the sessionless chain of the bootloader: Read, UnlockDevice and
// UserData are off, and the device has one ticket. The chain is the one the BLE class of the bootloader builds (BleVubCommunication) on
// the nRF8001 and on the ESP32 alike. The objects are static, as a device of a firmware is. The row subtracts SizeBaselineVubBle, the same
// transport over the same link, so only the Requests layer and the bootloader are counted.
using namespace VubBootloader;


constexpr std::size_t SizeVubPayloadBytes = 96;


inline uint32 sizeVubNowUs = 0;


inline uint32 SizeVubClockUs() {
	return sizeVubNowUs;
}


inline void SizeVubReceive(const Vub::Meta&, std::span<const uint8>) {
}


AFlash sizeFlash;
SizeDevice<FlashBootloader<>> sizeFlashCore(sizeFlash, SizeMemoryStart, SizeMemorySize);
using SizeVubDevice = VubBootloader::Device<SizeDevice<FlashBootloader<>>, sizeFlashCore, DefaultOptions>;
SizeBleAdapter sizeBleAdapter;
BleAdapter::CharacteristicStatic<20> sizeBleRx{ BleAdapter::Uuid(0x4243), { .write = true, .writeWithoutResponse = true } };
BleAdapter::CharacteristicStatic<20> sizeBleTx{ BleAdapter::Uuid(0x4244), { .notify = true } };
using SizeBleLinkType = Vub::BleLink<128, 128>;
SizeBleLinkType sizeBleLink(sizeBleAdapter, sizeBleRx, sizeBleTx);
using SizeVubStack = Vub::Stack<+[]() {
	return Vub::Builder()
		.SendQueue(4)
		.Layer<Vub::Requests<BootloaderCommandsOf<DefaultOptions>, DeviceHandlersOf<SizeDevice<FlashBootloader<>>, sizeFlashCore, DefaultOptions>>>().Tickets(DefaultOptions.tickets).AnswerPing(16).Transfers(1).PartBytes(TransferPartBytes)
		.Layer<Vub::ReliableOf<SizeVubPayloadBytes, 4>>().Sessionless().Retries(3).TimeoutMs(200).Window(4)
		.Transform<Vub::Crc<Checksum::Crc16Modbus>>()
		.Framing<Vub::Cobs>()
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
