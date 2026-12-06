#include "SimCheck.h"
#include <Protocols/VUB/Outbox.h>
#include <Protocols/VUB/Requests.h>
#include <Protocols/VUB/Requests/Transfer.h>
#include <Protocols/VUB/Requests/Wire.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <functional>
#include <limits>
#include <span>

using namespace VUB;

// The binding of a download's transfer entry to its request slot. The entry is bound in the same section that reserves the slot, before the
// REQUEST goes out, so a packet that arrives during the send (a loopback, or a download started inside the send) finds the right sink.
// The test outbox calls back on each REQUEST it is given, and the callback drives the packets that come during the send.


enum class BindCommand : uint8 {
	read = 0x33
};


enum class BindStatus : uint8 {
	done = 0
};


struct BindRead {
	uint8 which = 0;
};


namespace VUB {

template<>
struct BodyOf<BindRead> {
	static consteval auto Layout() {
		return Fields<BindRead>()
			.Field<&BindRead::which>();
	}
};

}


using BindCommands = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<BindCommand::read>()
			.Request<BindRead>()
			.Reply<BindStatus>()
			.Download()
			.TicketTimeoutMs(10000)
			.ReplyTimeoutMs(1000);
}>;


inline std::size_t bindFinalCalls = 0;


void OnBindFinal(const VUB::Final<BindStatus, VUB::NoBody>& reply) {
	(void)reply;
	bindFinalCalls++;
}


// The REQUESTs the outbox was given, and a callback for each one, with its index. The callback may send and deliver packets.
struct BindContext {
	std::array<std::array<uint8, 8>, 4> requests{};
	std::size_t requestCount = 0;
	std::function<void(std::size_t)> onRequest;
};


ResultStatus BindRecord(void* owner, std::span<const uint8> packet, const Meta&) {
	BindContext* context = static_cast<BindContext*>(owner);
	if (packet.size() >= 5 && packet[0] == RequestWire::KindRequest && context->requestCount < context->requests.size()) {
		for (std::size_t index = 0; index < 5; index++) {
			context->requests[context->requestCount][index] = packet[index];
		}

		context->requestCount++;
		if (context->onRequest) {
			context->onRequest(context->requestCount - 1);
		}
	}

	return ResultStatus::ok;
}


struct BindSession {
	uint8 number0 = 0;
	uint8 number1 = 0;
	uint8 tag = 0;
};


// The identity of the REQUEST at an index.
BindSession BindSessionOf(const BindContext& context, std::size_t index) {
	BindSession session{};
	session.number0 = context.requests[index][2];
	session.number1 = context.requests[index][3];
	session.tag = context.requests[index][4];
	return session;
}


// A sink that keeps the data at its offsets, counts the writes, and keeps the Finish of the transfer.
class BindSink : public VUB::ISink {
public:
	std::array<uint8, 1024> data{};
	std::array<uint8, 1024> writesAt{};
	std::size_t writeCalls = 0;
	std::size_t finishes = 0;
	ResultStatus finalResult = ResultStatus::notAvailable;


	ResultStatus Write(uint32 offset, std::span<const uint8> bytes) override {
		writeCalls++;
		for (std::size_t index = 0; index < bytes.size(); index++) {
			data[offset + index] = bytes[index];
		}

		writesAt[offset]++;
		return ResultStatus::ok;
	}


	void Finish(ResultStatus result, uint32 size, Result<uint32> crc) override {
		(void)size;
		(void)crc;
		finishes++;
		finalResult = result;
	}
};


// The byte of the sender's data at an offset.
uint8 BindByte(uint32 offset) {
	return static_cast<uint8>((offset * 59u + 7u) & 0xFFu);
}


template<typename LayerT>
bool BindStart(LayerT& layer, const BindSession& session, uint32 size, uint8 width, uint32 dataTag) {
	RequestWire::StartFields start{};
	start.number = static_cast<uint16>(session.number0 | (session.number1 << 8));
	start.tag = session.tag;
	start.size = size;
	start.partBytes = 50;
	start.width = width;
	start.dataTag = dataTag;
	std::array<uint8, RequestWire::StartSize> packet{};
	const std::size_t length = RequestWire::EncodeStart(start, std::span<uint8>(packet));
	return layer.Take(Meta{}, std::span<const uint8>(packet.data(), length)).IsOk();
}


template<typename LayerT>
bool BindPart(LayerT& layer, const BindSession& session, uint32 index, uint32 size) {
	const uint32 offset = index * 50u;
	const uint32 bytes = std::min<uint32>(50u, size - offset);
	std::array<uint8, 64> data{};
	for (uint32 byte = 0; byte < bytes; byte++) {
		data[byte] = BindByte(offset + byte);
	}

	RequestWire::PartFields part{};
	part.number = static_cast<uint16>(session.number0 | (session.number1 << 8));
	part.tag = session.tag;
	part.index = index;
	std::array<uint8, 64> packet{};
	const std::size_t length = RequestWire::EncodePart(part, std::span<const uint8>(data.data(), bytes), 3, std::span<uint8>(packet));
	return length > 0 && layer.Take(Meta{}, std::span<const uint8>(packet.data(), length)).IsOk();
}


template<typename LayerT>
bool BindFinal(LayerT& layer, const BindSession& session) {
	std::array<uint8, RequestWire::FinalHeader> packet{};
	packet[0] = RequestWire::KindFinal;
	packet[1] = session.number0;
	packet[2] = session.number1;
	packet[3] = session.tag;
	packet[4] = RequestWire::CodeOk;
	packet[5] = static_cast<uint8>(BindStatus::done);
	return layer.Take(Meta{}, std::span<const uint8>(packet.data(), packet.size())).IsOk();
}


using BindLayer = VUB::RequestsOf<BindCommands, VUB::Handlers<>, RequestsOptions{.open = 3, .transfers = 2, .partBytes = 50, .askRanges = 4, .transferWindow = 16}>;


// A START of a request that is sent from inside the send of another download's REQUEST must reach the sink of its own download, not the
// sink of the download whose send it is. The second download claims the second entry; its request takes the free slot, which is not
// the slot of the first request, whose entry is claimed but not bound yet.
void TestStaleEntryStartDoesNotReachTheNewSink() {
	BindContext context{};
	Outbox outbox(&context, &BindRecord, nullptr, nullptr);
	BindLayer layer{};
	BindLayer::Handle handle(layer, outbox);
	handle.SetSession(31);
	BindSink sinkFirst{};
	BindSink sinkSecond{};
	bool nested = false;
	bool nestedOk = false;
	bool secondStarted = false;

	context.onRequest = [&](std::size_t index) {
		if (index != 0 || nested) {
			return;
		}

		nested = true;
		Result<RequestId> second = handle.template Send<BindCommand::read, &OnBindFinal>(BindRead{0}, sinkSecond);
		nestedOk = second.IsOk();
		BindSession secondSession = BindSessionOf(context, 1);
		secondStarted = BindStart(layer, secondSession, 1000, 3, 0x6B);
	};

	Result<RequestId> first = handle.template Send<BindCommand::read, &OnBindFinal>(BindRead{0}, sinkFirst);
	SIM_EXPECT(first.IsOk());
	SIM_EXPECT(nestedOk && secondStarted);

	BindSession secondSession = BindSessionOf(context, 1);
	for (uint32 index = 0; index < 20; index++) {
		SIM_EXPECT(BindPart(layer, secondSession, index, 1000));
	}

	SIM_EXPECT(BindFinal(layer, secondSession));
	SIM_EXPECT(sinkSecond.finishes == 1 && sinkSecond.finalResult == ResultStatus::ok);
	SIM_EXPECT(sinkSecond.data[999] == BindByte(999));
	SIM_EXPECT(sinkFirst.writeCalls == 0 && sinkFirst.finishes == 0);
}


// The START of a download, delivered from inside the send of its own REQUEST (a loopback), starts the transfer: the parts and the FINAL that
// follow complete it with the data.
void TestOwnStartDuringTheSendStartsTheDownload() {
	BindContext context{};
	Outbox outbox(&context, &BindRecord, nullptr, nullptr);
	BindLayer layer{};
	BindLayer::Handle handle(layer, outbox);
	handle.SetSession(32);
	BindSink sink{};
	bool started = false;
	bool fired = false;

	context.onRequest = [&](std::size_t index) {
		if (fired) {
			return;
		}

		fired = true;
		BindSession session = BindSessionOf(context, index);
		started = BindStart(layer, session, 1000, 3, 0x5A);
	};

	Result<RequestId> sent = handle.template Send<BindCommand::read, &OnBindFinal>(BindRead{0}, sink);
	SIM_EXPECT(sent.IsOk());
	SIM_EXPECT(started);

	BindSession session = BindSessionOf(context, 0);
	for (uint32 index = 0; index < 20; index++) {
		SIM_EXPECT(BindPart(layer, session, index, 1000));
	}

	SIM_EXPECT(BindFinal(layer, session));
	SIM_EXPECT(sink.finishes == 1 && sink.finalResult == ResultStatus::ok);
	SIM_EXPECT(sink.data[999] == BindByte(999) && sink.writesAt[0] == 1);
}


int main() {
	TestStaleEntryStartDoesNotReachTheNewSink();
	TestOwnStartDuringTheSendStartsTheDownload();
	return SimFinish("TestVubDownloadBinding");
}
