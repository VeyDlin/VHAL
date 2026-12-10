#include "SizeDevice.h"
#include "SizeLink.h"
#include <Protocols/VUB/Framing/Cobs.h>
#include <Protocols/VUB/Layer/Reliable.h>
#include <Protocols/VUB/Requests.h>
#include <Protocols/VUB/Stack.h>
#include <Protocols/VUB/Transform/Crc.h>
#include <Utilities/Bootloader/Vub/Commands.h>
#include <Utilities/Bootloader/Vub/Device.h>
#include <Utilities/Checksum/CRC/Preset/Crc16Modbus.h>
#include <cstddef>


// FLASHBootloader over VUB with every option on and four tickets: the command set of the earlier measures, with Read, UnlockDevice and
// UserData. The objects are static, as a device of a firmware is, so the RAM of the row holds the bootloader's buffers. The VUB row subtracts
// the transport of SizeBaselineVub, which has the same link, Reliable, CRC and COBS with nothing above them.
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
using SizeVubDevice = VubBootloader::Device<SizeDevice<FLASHBootloader<>>, sizeFlashCore, AllOptions>;
SizeStreamLink sizeStreamLink;
using SizeVubStack = VUB::Stack<+[]() {
	return VUB::Builder()
		.SendQueue(4)
		.Layer<VUB::Requests<BootloaderCommandsOf<AllOptions>, DeviceHandlersOf<SizeDevice<FLASHBootloader<>>, sizeFlashCore, AllOptions>>>().Tickets(AllOptions.tickets).AnswerPing(16).Transfers(1).PartBytes(TransferPartBytes)
		.Layer<VUB::ReliableOf<SizeVubPayloadBytes, 4>>().Sessionless().Retries(3).TimeoutMs(200).Window(4)
		.Transform<VUB::Crc<Checksum::Crc16Modbus>>()
		.Framing<VUB::Cobs>()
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
