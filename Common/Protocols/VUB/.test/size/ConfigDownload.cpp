// Configuration of a download requester for the size table: one transfer, no CRC, over COBS on a stream link. The flag picks the role:
//   SIZE_ROLE   0: no layer (the baseline, the same chain with no requests layer); 1: a download requester (Open(1), Transfers(1)).
//   SIZE_CRC    1: the requester checks the transfer's CRC-32 (TransferCrc()); 0 (the default): no CRC.
#include "SizeWire.h"
#include <Protocols/VUB/Framing/Cobs.h>
#include <Protocols/VUB/Requests.h>
#include <Protocols/VUB/Requests/Transfer.h>
#include <Protocols/VUB/Stack.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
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


namespace VUB {

template<>
struct BodyOf<DownloadBody> {
	static consteval auto Layout() {
		return Fields<DownloadBody>()
			.Field<&DownloadBody::value>();
	}
};

}


using DownloadCommands = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<DownloadCommand::read>()
			.Request<DownloadBody>()
			.Reply<DownloadStatus>()
			.Download()
			.ReplyTimeoutMs(1000)
			.TicketTimeoutMs(1000);
}>;


// A sink that takes the data and drops it: the size of the program does not depend on where the bytes go.
class DownloadSizeSink : public VUB::ISink {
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


void OnDownloadFinal(const VUB::Final<DownloadStatus, VUB::NoBody>& reply) {
	sizeReceived = sizeReceived + static_cast<uint32>(reply.result);
}


#if SIZE_ROLE == 1 && SIZE_CRC == 1
#define SIZE_UPPER .Layer<VUB::Requests<DownloadCommands, VUB::Handlers<>>>().Open(1).Transfers(1).TransferCrc()
#elif SIZE_ROLE == 1
#define SIZE_UPPER .Layer<VUB::Requests<DownloadCommands, VUB::Handlers<>>>().Open(1).Transfers(1)
#else
#define SIZE_UPPER
#endif


using DownloadStack = VUB::Stack<+[]() {
	return VUB::Builder()
		SIZE_UPPER
		.Framing<VUB::Cobs>()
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
