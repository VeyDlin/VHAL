#include "SizeDevice.h"
#include "SizeLink.h"
#include <Protocols/Vub/Framing/Cobs.h>
#include <Protocols/Vub/Layer/Reliable.h>
#include <Protocols/Vub/Requests.h>
#include <Protocols/Vub/Stack.h>
#include <Protocols/Vub/Transform/Crc.h>
#include <Utilities/Bootloader/Vub/Commands.h>
#include <Utilities/Bootloader/Vub/Device.h>
#include <Utilities/Checksum/Crc/Preset/Crc16Modbus.h>
#include <cstddef>


// FlashBootloader over VUB with every option on and four tickets: the command set of the earlier measures, with Read, UnlockDevice and
// UserData. The objects are static, as a device of a firmware is, so the RAM of the row holds the bootloader's buffers. The VUB row subtracts
// the transport of SizeBaselineVub, which has the same link, Reliable, CRC and COBS with nothing above them.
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
using SizeVubDevice = VubBootloader::Device<SizeDevice<FlashBootloader<>>, sizeFlashCore, AllOptions>;
SizeStreamLink sizeStreamLink;
using SizeVubStack = Vub::Stack<+[]() {
	return Vub::Builder()
		.SendQueue(4)
		.Layer<Vub::Requests<BootloaderCommandsOf<AllOptions>, DeviceHandlersOf<SizeDevice<FlashBootloader<>>, sizeFlashCore, AllOptions>>>().Tickets(AllOptions.tickets).AnswerPing(16).Transfers(1).PartBytes(TransferPartBytes)
		.Layer<Vub::ReliableOf<SizeVubPayloadBytes, 4>>().Sessionless().Retries(3).TimeoutMs(200).Window(4)
		.Transform<Vub::Crc<Checksum::Crc16Modbus>>()
		.Framing<Vub::Cobs>()
		.Link<SizeStreamLink>()
		.MaxPayload(SizeVubPayloadBytes)
		.ReceiveRing(1024)
		.OnReceive<&SizeVubReceive>()
		.Clock<&SizeVubClockUs>();
}>;
SizeVubStack sizeVubStack(sizeStreamLink);


void SizeRun() {
	for (uint32 round = 0; round < SizeRounds; round++) {
		sizeVubStack.Process();
		SizeVubDevice::Process(round);
	}
}
