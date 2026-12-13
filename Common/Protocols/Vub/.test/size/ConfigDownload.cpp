// Configuration of a download for the size table: one transfer, over COBS on a stream link. The flag picks the role:
//   SIZE_ROLE   0: no layer (the baseline, the same chain with no requests layer); 1: a download requester (Open(1), Transfers(1));
//               2: a download responder (Tickets(1), Transfers(1)), which serves a MemorySource.
//   SIZE_CRC    1: the transfer checks its CRC-32 (TransferCrc()); 0 (the default): no CRC.
#include "SizeWire.h"
#include <Drivers/Memory/RandomAccess/IRandomAccessMemory.h>
#include <Protocols/Vub/Framing/Cobs.h>
#include <Protocols/Vub/Requests.h>
#include <Protocols/Vub/Requests/Transfer.h>
#include <Protocols/Vub/Stack.h>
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


enum class DownloadStatus : uint8 {
	done = 0
};


enum class DownloadCommand : uint8 {
	read = 0x20
};


struct DownloadBody {
	uint16 value = 0;
};


namespace Vub {

template<>
struct BodyOf<DownloadBody> {
	static consteval auto Layout() {
		return Fields<DownloadBody>()
			.Field<&DownloadBody::value>();
	}
};

}


using DownloadCommands = Vub::CommandSet<+[]() {
	return Vub::Commands()
		.Command<DownloadCommand::read>()
			.Request<DownloadBody>()
			.Reply<DownloadStatus>()
			.Download()
			.ReplyTimeoutMs(1000)
			.TicketTimeoutMs(1000);
}>;


// A sink that takes the data and drops it: the size of the program does not depend on where the bytes go.
class DownloadSizeSink : public Vub::ISink {
public:
	ResultStatus Write(uint32 offset, std::span<const uint8> bytes) override {
		(void)offset;
		sizeReceived = sizeReceived + static_cast<uint32>(bytes.size());
		return ResultStatus::ok;
	}


	void Finish(ResultStatus result, uint32 size, Result<uint32> crc) override {
		(void)result;
		(void)size;
		(void)crc;
	}
};


void OnDownloadFinal(const Vub::Final<DownloadStatus, Vub::NoBody>& reply) {
	sizeReceived = sizeReceived + static_cast<uint32>(reply.result);
}


// The responder's source: a memory that the program keeps in RAM, read through a MemorySource. The responder role only links it.
#if SIZE_ROLE == 2
constexpr uint32 sizeMemoryBytes = 256;


inline std::array<uint8, sizeMemoryBytes> sizeMemoryContents{};


class SizeReadable : public IReadableMemory {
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
};


inline SizeReadable sizeReadable{};
inline Vub::MemorySource sizeSource(sizeReadable, 0, sizeMemoryBytes, 1);


void OnDownloadRead(Vub::Ticket<DownloadCommands, DownloadCommand::read> ticket, const DownloadBody& body) {
	(void)body;
	(void)ticket.Send(sizeSource, DownloadStatus::done);
}


using DownloadHandlers = Vub::Handlers<
	Vub::On<DownloadCommand::read, &OnDownloadRead>>;
#endif


#if SIZE_ROLE == 1 && SIZE_CRC == 1
#define SIZE_UPPER .Layer<Vub::Requests<DownloadCommands, Vub::Handlers<>>>().Open(1).Transfers(1).TransferCrc()
#elif SIZE_ROLE == 1
#define SIZE_UPPER .Layer<Vub::Requests<DownloadCommands, Vub::Handlers<>>>().Open(1).Transfers(1)
#elif SIZE_ROLE == 2 && SIZE_CRC == 1
#define SIZE_UPPER .Layer<Vub::Requests<DownloadCommands, DownloadHandlers>>().Tickets(1).Transfers(1).TransferCrc()
#elif SIZE_ROLE == 2
#define SIZE_UPPER .Layer<Vub::Requests<DownloadCommands, DownloadHandlers>>().Tickets(1).Transfers(1)
#else
#define SIZE_UPPER
#endif


using DownloadStack = Vub::Stack<+[]() {
	return Vub::Builder()
		SIZE_UPPER
		.Framing<Vub::Cobs>()
		.Link<SizeStreamLink>()
		.MaxPayload(40)
		.OnReceive<&SizeReceive>()
		.Clock<&SizeClock>();
}>;


SizeStreamLink sizeLink;
DownloadStack sizeStack(sizeLink);


void SizeRun() {
#if SIZE_ROLE == 1
	auto handle = sizeStack.Requests();
	handle.SetSession(1);
	DownloadSizeSink sink{};
	(void)handle.template Send<DownloadCommand::read, &OnDownloadFinal>(DownloadBody{}, sink);
#endif
	SizeRunStream(sizeStack);
}
