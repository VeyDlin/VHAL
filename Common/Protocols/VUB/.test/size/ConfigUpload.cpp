// Configuration of an upload responder for the size table: the bootloader's shape, one ticket and one transfer over a sessionless Reliable
// chain with a window of 1, the CRC-8 and COBS over a stream link, and a MemorySink over a RAM window. The flag picks the role:
//   SIZE_ROLE   0: no requests layer (the baseline, the same chain); 1: an upload responder (Tickets(1), Transfers(1)).
//   SIZE_CRC    1: the responder checks the transfer's CRC-32 (TransferCrc()); 0 (the default): no CRC.
// The chain is the bootloader's shape of TestVubUploadShape.cpp: ReliableOf<40, 1> with a window of 1, sessionless, 40-byte payloads.
#include "SizeWire.h"
#include <Drivers/Memory/RandomAccess/IRandomAccessMemory.h>
#include <Protocols/VUB/Framing/Cobs.h>
#include <Protocols/VUB/Layer/Reliable.h>
#include <Protocols/VUB/Requests.h>
#include <Protocols/VUB/Requests/Transfer.h>
#include <Protocols/VUB/Stack.h>
#include <Protocols/VUB/Transform/Crc.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


#ifndef SIZE_ROLE
#define SIZE_ROLE 1
#endif


#ifndef SIZE_CRC
#define SIZE_CRC 0
#endif


enum class UploadStatus : uint8 {
	done = 0
};


enum class UploadCommand : uint8 {
	write = 0x30
};


struct UploadBody {
	uint16 value = 0;
};


namespace VUB {

template<>
struct BodyOf<UploadBody> {
	static consteval auto Layout() {
		return Fields<UploadBody>()
			.Field<&UploadBody::value>();
	}
};

}


using UploadCommands = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<UploadCommand::write>()
			.Request<UploadBody>()
			.Reply<UploadStatus>()
			.Upload()
			.ReplyTimeoutMs(1000)
			.TicketTimeoutMs(1000);
}>;


// The RAM window of the bootloader's sink. Its size does not depend on where the bytes go: the program keeps the bytes it writes.
// The sink exists only in the responder role, so the baseline links none of it.
#if SIZE_ROLE == 1
constexpr uint32 sizeMemoryBytes = 256;


inline std::array<uint8, sizeMemoryBytes> sizeMemoryContents{};


class SizeMemory : public IRandomAccessMemory {
public:
	uint32 GetCapacity() const override {
		return sizeMemoryBytes;
	}


	ResultStatus Read(uint32 address, std::span<uint8> data) override {
		if (static_cast<std::size_t>(address) + data.size() > sizeMemoryBytes) {
			return ResultStatus::outOfRange;
		}

		for (std::size_t index = 0; index < data.size(); index++) {
			data[index] = sizeMemoryContents[address + index];
		}

		return ResultStatus::ok;
	}


	ResultStatus Write(uint32 address, std::span<const uint8> data) override {
		if (static_cast<std::size_t>(address) + data.size() > sizeMemoryBytes) {
			return ResultStatus::outOfRange;
		}

		for (std::size_t index = 0; index < data.size(); index++) {
			sizeMemoryContents[address + index] = data[index];
		}

		return ResultStatus::ok;
	}
};


inline SizeMemory sizeMemory{};
inline VUB::MemorySink sizeSink(sizeMemory, 0, sizeMemoryBytes);


void OnUploadWrite(VUB::Ticket<UploadCommands, UploadCommand::write> ticket, const UploadBody& body) {
	(void)body;
	(void)ticket.Receive(sizeSink, UploadStatus::done);
}


using UploadHandlers = VUB::Handlers<
	VUB::On<UploadCommand::write, &OnUploadWrite>>;


#if SIZE_CRC == 1
#define SIZE_UPPER .Layer<VUB::Requests<UploadCommands, UploadHandlers>>().Tickets(1).Transfers(1).TransferCrc()
#else
#define SIZE_UPPER .Layer<VUB::Requests<UploadCommands, UploadHandlers>>().Tickets(1).Transfers(1)
#endif
#else
#define SIZE_UPPER
#endif


using SizeStack = VUB::Stack<+[]() {
	return VUB::Builder()
		SIZE_UPPER
		.Layer<VUB::ReliableOf<40, 1>>().Sessionless().Retries(3).Window(1)
		.Transform<VUB::Crc<Checksum::Crc<Checksum::CrcParameters().Width(8).Polynomial(0x07).Initial(0xFF).FinalXor(0x00).Check(0xFB)>>>()
		.Framing<VUB::Cobs>()
		.Link<SizeStreamLink>()
		.MaxPayload(40)
		.OnReceive<&SizeReceive>()
		.Clock<&SizeClock>();
}>;


SizeStreamLink sizeLink;
SizeStack sizeStack(sizeLink);


// The sessionless chain needs no boot value: the first Send starts the run, as in ConfigISessionless.
void SizeRun() {
	SizeRunReliable(sizeStack);
}
