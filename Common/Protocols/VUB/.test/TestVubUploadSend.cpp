#include "SimCheck.h"
#include <Protocols/VUB/Outbox.h>
#include <Protocols/VUB/Requests.h>
#include <Protocols/VUB/Requests/Transfer.h>
#include <Protocols/VUB/Requests/Wire.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>

using namespace VUB;

// The requester of an upload: a request carries the START tail after its body, the requester answers each UPLOAD ASK with UPLOAD PARTs on the
// bulk lane, sends END after the ask that says done, and frees its source at the FINAL. The test plays the responder through the wire's
// encoders, and reads the packets the layer sends. The reply timeout of the command is one second.


enum class UploadCommand : uint8 {
	write = 0x41
};


enum class UploadStatus : uint8 {
	done = 0
};


struct UploadBody {
	uint8 which = 0;
};


namespace VUB {

template<>
struct BodyOf<UploadBody> {
	static consteval auto Layout() {
		return Fields<UploadBody>()
			.Field<&UploadBody::which>();
	}
};

}


using UploadCommands = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<UploadCommand::write>()
			.Request<UploadBody>()
			.Reply<UploadStatus>()
			.Upload()
			.TicketTimeoutMs(10000)
			.ReplyTimeoutMs(1000);
}>;


inline std::size_t uploadFinalCalls = 0;
inline ResultStatus uploadFinalResult = ResultStatus::notAvailable;
inline bool uploadFinalDataChanged = false;


void OnUploadFinal(const VUB::Final<UploadStatus, VUB::NoBody>& reply) {
	uploadFinalCalls++;
	uploadFinalResult = reply.result;
	uploadFinalDataChanged = reply.DataChanged();
}


// The packets the layer sent: up to 64 of them, each kept up to 64 bytes.
struct UploadLog {
	std::array<std::array<uint8, 64>, 64> packets{};
	std::array<std::size_t, 64> lengths{};
	std::size_t count = 0;
};


ResultStatus RecordUpload(void* owner, std::span<const uint8> packet, const Meta&) {
	UploadLog* log = static_cast<UploadLog*>(owner);
	if (log->count < log->packets.size()) {
		const std::size_t length = packet.size() < 64 ? packet.size() : 64;
		for (std::size_t index = 0; index < length; index++) {
			log->packets[log->count][index] = packet[index];
		}

		log->lengths[log->count] = packet.size();
	}

	log->count++;
	return ResultStatus::ok;
}


// The byte of the source at an offset.
uint8 UploadByte(uint32 offset) {
	return static_cast<uint8>((offset * 37u + 11u) & 0xFFu);
}


// A source of size bytes with a data tag. Every call of Read is counted, busy ones too; the next busyReads calls answer busy.
class UploadSource : public VUB::ISource {
public:
	uint32 size = 1000;
	uint32 tag = 0x5A;
	std::size_t reads = 0;
	std::size_t busyReads = 0;
	bool broken = false;


	uint32 Size() const override {
		return size;
	}


	uint32 Tag() const override {
		return tag;
	}


	ResultStatus Read(uint32 offset, std::span<uint8> bytes) override {
		reads++;
		if (broken) {
			return ResultStatus::notAvailable;
		}

		if (busyReads > 0) {
			busyReads--;
			return ResultStatus::busy;
		}

		for (std::size_t index = 0; index < bytes.size(); index++) {
			bytes[index] = UploadByte(offset + static_cast<uint32>(index));
		}

		return ResultStatus::ok;
	}
};


// The requester of the tests: two open requests and one transfer, parts of 50 bytes, and a stall count that is not reached.
using UploadLayer = VUB::RequestsOf<UploadCommands, VUB::Handlers<>, RequestsOptions{.open = 2, .transfers = 1, .partBytes = 50, .askRanges = 4, .stallAsks = 3}>;

// The same requester with a largest transfer of 100 bytes, so a source of 1000 bytes is refused.
using UploadSmallLayer = VUB::RequestsOf<UploadCommands, VUB::Handlers<>, RequestsOptions{.open = 1, .transfers = 1, .partBytes = 50, .maxTransferBytes = 100, .askRanges = 4}>;


// The number and the tag of the request a test sent, read from its packet: the number is at 2, the tag at 4 of the request header.
struct UploadSession {
	uint8 number0 = 0;
	uint8 number1 = 0;
	uint8 tag = 0;
};


UploadSession UploadIdentity(const UploadLog& log) {
	UploadSession session{};
	if (log.count > 0) {
		session.number0 = log.packets[0][2];
		session.number1 = log.packets[0][3];
		session.tag = log.packets[0][4];
	}

	return session;
}


template<typename HandleT>
Result<RequestId> SendUpload(HandleT& handle, ISource& source, uint8 which) {
	return handle.template Send<UploadCommand::write, &OnUploadFinal>(UploadBody{which}, source);
}


// An UPLOAD ASK of the request: its ranges are count ranges of length parts from first, and done is the flag of the ask that says done.
template<typename LayerT>
bool TakeUploadAsk(LayerT& layer, const UploadSession& session, uint8 flags, uint32 first, uint16 length, uint8 count) {
	RequestWire::AskFields ask{};
	ask.number = static_cast<uint16>(session.number0 | (session.number1 << 8));
	ask.tag = session.tag;
	ask.flags = flags;
	ask.dataTag = 0x5A;
	ask.count = count;
	std::array<RequestWire::PartRange, 1> ranges{};
	ranges[0].first = first;
	ranges[0].length = length;
	std::array<uint8, 64> packet{};
	const std::size_t size = RequestWire::EncodeUploadAsk(ask, std::span<const RequestWire::PartRange>(ranges.data(), count), 3, std::span<uint8>(packet));
	return size > 0 && layer.Take(Meta{}, std::span<const uint8>(packet.data(), size)).IsOk();
}


// A FINAL of the request: the code and the user status, with the request's number and tag.
template<typename LayerT>
bool TakeUploadFinal(LayerT& layer, const UploadSession& session, uint8 code, uint8 status) {
	std::array<uint8, RequestWire::FinalHeader> packet{};
	packet[0] = RequestWire::KindFinal;
	packet[1] = session.number0;
	packet[2] = session.number1;
	packet[3] = session.tag;
	packet[4] = code;
	packet[5] = status;
	return layer.Take(Meta{}, std::span<const uint8>(packet.data(), packet.size())).IsOk();
}


// The requester's bulk packet, taken as the stack takes it. True when a packet came, which is then in out with its length.
template<typename LayerT>
bool NextBulk(LayerT& layer, std::array<uint8, 64>& out, std::size_t& length) {
	Meta meta{};
	Result<std::size_t> part = layer.Next(meta, std::span<uint8>(out));
	if (part.IsOk()) {
		length = part.Value();
	}

	return part.IsOk();
}


// The request of an upload is its header, the user body, then the START tail: size, part size, width and data tag. Read in hex: the body is 7,
// and the tail is 1000 bytes in parts of 50, with a part number of 3 bytes and the data tag 0x5A.
void TestRequestCarriesTheTailAfterTheBody() {
	UploadLog log{};
	Outbox outbox(&log, &RecordUpload, nullptr, nullptr);
	UploadLayer layer{};
	UploadLayer::Handle handle(layer, outbox);
	handle.SetSession(21);
	UploadSource source{};
	SIM_EXPECT(SendUpload(handle, source, 7).IsOk());
	SIM_EXPECT(log.count == 1);
	SIM_EXPECT(log.lengths[0] == 17);

	const std::array<uint8, 64>& packet = log.packets[0];
	SIM_EXPECT(packet[0] == RequestWire::KindRequest);
	SIM_EXPECT(packet[1] == 0x41);
	SIM_EXPECT(packet[4] == 21);
	SIM_EXPECT(packet[5] == 0x07);

	const std::array<uint8, 11> tail = {0xE8, 0x03, 0x00, 0x00, 0x32, 0x00, 0x03, 0x5A, 0x00, 0x00, 0x00};
	for (std::size_t index = 0; index < tail.size(); index++) {
		SIM_EXPECT(packet[6 + index] == tail[index]);
	}
}


// The parts of an ask go out on the bulk lane, one per call, read from the source: a part is PART kind, its number and tag, the index in
// width bytes, and the bytes of the source at the part's offset.
void TestAskedPartsAreSent() {
	UploadLog log{};
	Outbox outbox(&log, &RecordUpload, nullptr, nullptr);
	UploadLayer layer{};
	UploadLayer::Handle handle(layer, outbox);
	handle.SetSession(21);
	UploadSource source{};
	SIM_EXPECT(SendUpload(handle, source, 7).IsOk());
	const UploadSession session = UploadIdentity(log);
	SIM_EXPECT(TakeUploadAsk(layer, session, 0, 0, 2, 1));

	for (uint32 index = 0; index < 2; index++) {
		std::array<uint8, 64> out{};
		std::size_t length = 0;
		SIM_EXPECT(NextBulk(layer, out, length));
		SIM_EXPECT(out[0] == RequestWire::KindUploadPart);
		SIM_EXPECT(out[1] == session.number0 && out[2] == session.number1 && out[3] == session.tag);
		SIM_EXPECT(out[4] == index && out[5] == 0 && out[6] == 0);
		SIM_EXPECT(length == 7 + 50);
		for (uint32 byte = 0; byte < 50; byte++) {
			SIM_EXPECT(out[7 + byte] == UploadByte(index * 50u + byte));
		}
	}

	std::array<uint8, 64> out{};
	std::size_t length = 0;
	SIM_EXPECT(!NextBulk(layer, out, length));
	SIM_EXPECT(source.reads == 2);
}


// A source that answers busy sends nothing this time: the same part is read again at the next call, and it goes out then.
void TestBusySourceIsTriedAgain() {
	UploadLog log{};
	Outbox outbox(&log, &RecordUpload, nullptr, nullptr);
	UploadLayer layer{};
	UploadLayer::Handle handle(layer, outbox);
	handle.SetSession(21);
	UploadSource source{};
	SIM_EXPECT(SendUpload(handle, source, 7).IsOk());
	const UploadSession session = UploadIdentity(log);
	SIM_EXPECT(TakeUploadAsk(layer, session, 0, 3, 1, 1));

	source.busyReads = 1;
	std::array<uint8, 64> out{};
	std::size_t length = 0;
	SIM_EXPECT(!NextBulk(layer, out, length));
	SIM_EXPECT(NextBulk(layer, out, length));
	SIM_EXPECT(out[0] == RequestWire::KindUploadPart && out[4] == 3);
	SIM_EXPECT(out[7] == UploadByte(150));
	SIM_EXPECT(source.reads == 2);
}


// The ask that says done ends the parts: the next Process sends END with the request's number and tag and the code ok, and no END before it.
void TestEndAfterDone() {
	UploadLog log{};
	Outbox outbox(&log, &RecordUpload, nullptr, nullptr);
	UploadLayer layer{};
	UploadLayer::Handle handle(layer, outbox);
	handle.SetSession(21);
	UploadSource source{};
	SIM_EXPECT(SendUpload(handle, source, 7).IsOk());
	const UploadSession session = UploadIdentity(log);

	layer.Process(1000, outbox);
	SIM_EXPECT(log.count == 1);
	SIM_EXPECT(TakeUploadAsk(layer, session, RequestWire::AskDoneFlag, 0, 0, 0));
	layer.Process(2000, outbox);
	SIM_EXPECT(log.count == 2);
	SIM_EXPECT(log.lengths[1] == 5);
	const std::array<uint8, 64>& end = log.packets[1];
	SIM_EXPECT(end[0] == RequestWire::KindEnd);
	SIM_EXPECT(end[1] == session.number0 && end[2] == session.number1 && end[3] == session.tag);
	SIM_EXPECT(end[4] == RequestWire::CodeOk);
}


// Each ask re-arms the deadline of the request, to twice the reply timeout while parts are missing (spec 4.2, step 3e). The first ask comes at
// 0.9 s, so the deadline is 0.9 s + 2 s = 2.9 s: the request is open at 1.9 s, and it times out at 2.9 s, and not before.
void TestEachAskRearmsTheDeadline() {
	UploadLog log{};
	Outbox outbox(&log, &RecordUpload, nullptr, nullptr);
	UploadLayer layer{};
	UploadLayer::Handle handle(layer, outbox);
	handle.SetSession(21);
	UploadSource source{};
	uploadFinalCalls = 0;
	SIM_EXPECT(SendUpload(handle, source, 7).IsOk());
	const UploadSession session = UploadIdentity(log);

	layer.Process(1000, outbox);
	SIM_EXPECT(TakeUploadAsk(layer, session, 0, 0, 1, 1));
	layer.Process(900000, outbox);
	layer.Process(1500000, outbox);
	layer.Process(1900000, outbox);
	SIM_EXPECT(uploadFinalCalls == 0);

	layer.Process(2800000, outbox);
	SIM_EXPECT(uploadFinalCalls == 0);

	layer.Process(2900000, outbox);
	SIM_EXPECT(uploadFinalCalls == 1);
	SIM_EXPECT(uploadFinalResult == ResultStatus::timeout);
}


// The FINAL of the request frees the source: after it, a stale ask finds no request, and no call reads the source again.
void TestFinalFreesTheSource() {
	UploadLog log{};
	Outbox outbox(&log, &RecordUpload, nullptr, nullptr);
	UploadLayer layer{};
	UploadLayer::Handle handle(layer, outbox);
	handle.SetSession(21);
	UploadSource source{};
	uploadFinalCalls = 0;
	SIM_EXPECT(SendUpload(handle, source, 7).IsOk());
	const UploadSession session = UploadIdentity(log);

	SIM_EXPECT(TakeUploadAsk(layer, session, RequestWire::AskDoneFlag, 0, 0, 0));
	layer.Process(1000, outbox);
	SIM_EXPECT(TakeUploadFinal(layer, session, RequestWire::CodeOk, static_cast<uint8>(UploadStatus::done)));
	layer.Process(2000, outbox);
	SIM_EXPECT(uploadFinalCalls == 1 && uploadFinalResult == ResultStatus::ok);

	const std::size_t readsAtFinal = source.reads;
	SIM_EXPECT(TakeUploadAsk(layer, session, 0, 0, 2, 1));
	std::array<uint8, 64> out{};
	std::size_t length = 0;
	SIM_EXPECT(!NextBulk(layer, out, length));
	layer.Process(3000, outbox);
	SIM_EXPECT(source.reads == readsAtFinal);
}


// END went out and no FINAL comes: the request's deadline, which now guards the FINAL, ends it with timeout, and the source is freed.
void TestLostFinalEndsWithTimeout() {
	UploadLog log{};
	Outbox outbox(&log, &RecordUpload, nullptr, nullptr);
	UploadLayer layer{};
	UploadLayer::Handle handle(layer, outbox);
	handle.SetSession(21);
	UploadSource source{};
	uploadFinalCalls = 0;
	SIM_EXPECT(SendUpload(handle, source, 7).IsOk());
	const UploadSession session = UploadIdentity(log);

	layer.Process(1000, outbox);
	SIM_EXPECT(TakeUploadAsk(layer, session, RequestWire::AskDoneFlag, 0, 0, 0));
	layer.Process(2000, outbox);
	SIM_EXPECT(log.count == 2 && log.packets[1][0] == RequestWire::KindEnd);

	// The deadline that guards the FINAL is armed by the first Process after the END, here at 3000 us, and ends the request 1 s later.
	layer.Process(3000, outbox);
	layer.Process(1002999u, outbox);
	SIM_EXPECT(uploadFinalCalls == 0);
	layer.Process(1003000u, outbox);
	SIM_EXPECT(uploadFinalCalls == 1);
	SIM_EXPECT(uploadFinalResult == ResultStatus::timeout);

	const std::size_t readsAtEnd = source.reads;
	std::array<uint8, 64> out{};
	std::size_t length = 0;
	SIM_EXPECT(!NextBulk(layer, out, length));
	SIM_EXPECT(source.reads == readsAtEnd);
}


// The source's tag changes after the first part went out: the next UPLOAD ASK carries the old tag, so the request ends with invalidData at once,
// and its final says the data changed.
void TestSourceTagChangeEndsWithDataChanged() {
	UploadLog log{};
	Outbox outbox(&log, &RecordUpload, nullptr, nullptr);
	UploadLayer layer{};
	UploadLayer::Handle handle(layer, outbox);
	handle.SetSession(21);
	UploadSource source{};
	uploadFinalCalls = 0;
	uploadFinalDataChanged = false;
	SIM_EXPECT(SendUpload(handle, source, 7).IsOk());
	const UploadSession session = UploadIdentity(log);

	SIM_EXPECT(TakeUploadAsk(layer, session, 0, 0, 1, 1));
	std::array<uint8, 64> out{};
	std::size_t length = 0;
	SIM_EXPECT(NextBulk(layer, out, length));
	SIM_EXPECT(out[0] == RequestWire::KindUploadPart && out[4] == 0);

	source.tag = 0x5B;
	SIM_EXPECT(TakeUploadAsk(layer, session, 0, 1, 1, 1));
	layer.Process(1000, outbox);

	SIM_EXPECT(uploadFinalCalls == 1);
	SIM_EXPECT(uploadFinalResult == ResultStatus::invalidData);
	SIM_EXPECT(uploadFinalDataChanged);
}


// A layer with one transfer refuses a second upload while the first runs (busy), and a source larger than the largest transfer is refused
// with invalidParameter, before any request is sent.
void TestRefusals() {
	UploadLog log{};
	Outbox outbox(&log, &RecordUpload, nullptr, nullptr);
	UploadLayer layer{};
	UploadLayer::Handle handle(layer, outbox);
	handle.SetSession(21);
	UploadSource first{};
	UploadSource second{};
	SIM_EXPECT(SendUpload(handle, first, 7).IsOk());
	SIM_EXPECT(SendUpload(handle, second, 8).IsErr());
	SIM_EXPECT(log.count == 1);

	UploadLog smallLog{};
	Outbox smallOutbox(&smallLog, &RecordUpload, nullptr, nullptr);
	UploadSmallLayer smallLayer{};
	UploadSmallLayer::Handle smallHandle(smallLayer, smallOutbox);
	smallHandle.SetSession(21);
	UploadSource large{};
	SIM_EXPECT(SendUpload(smallHandle, large, 7).Error() == ResultStatus::invalidParameter);
	SIM_EXPECT(smallLog.count == 0);
}


// A source that fails a read ends the request: the requester sends CANCEL to the responder for the request, once, and the request ends with the
// error of its code, invalidData, at once. The source is freed by the end, so no read comes after it.
void TestSourceErrorCancelsTheRequest() {
	UploadLog log{};
	Outbox outbox(&log, &RecordUpload, nullptr, nullptr);
	UploadLayer layer{};
	UploadLayer::Handle handle(layer, outbox);
	handle.SetSession(21);
	UploadSource source{};
	uploadFinalCalls = 0;
	SIM_EXPECT(SendUpload(handle, source, 7).IsOk());
	const UploadSession session = UploadIdentity(log);

	SIM_EXPECT(TakeUploadAsk(layer, session, 0, 0, 1, 1));
	source.broken = true;
	std::array<uint8, 64> out{};
	std::size_t length = 0;
	SIM_EXPECT(!NextBulk(layer, out, length));
	const std::size_t sentBefore = log.count;
	layer.Process(1000, outbox);

	SIM_EXPECT(uploadFinalCalls == 1 && uploadFinalResult == ResultStatus::invalidData);
	SIM_EXPECT(log.count == sentBefore + 1);
	SIM_EXPECT(log.lengths[sentBefore] == RequestWire::CancelSize);
	const std::array<uint8, 64>& cancel = log.packets[sentBefore];
	SIM_EXPECT(cancel[0] == RequestWire::KindCancel);
	SIM_EXPECT(cancel[1] == session.number0 && cancel[2] == session.number1);
	SIM_EXPECT(cancel[3] == session.tag);

	layer.Process(2000, outbox);
	SIM_EXPECT(log.count == sentBefore + 1);
	SIM_EXPECT(uploadFinalCalls == 1);
}


int main() {
	TestRequestCarriesTheTailAfterTheBody();
	TestAskedPartsAreSent();
	TestBusySourceIsTriedAgain();
	TestEndAfterDone();
	TestEachAskRearmsTheDeadline();
	TestFinalFreesTheSource();
	TestLostFinalEndsWithTimeout();
	TestSourceErrorCancelsTheRequest();
	TestSourceTagChangeEndsWithDataChanged();
	TestRefusals();
	return SimFinish("TestVubUploadSend");
}
