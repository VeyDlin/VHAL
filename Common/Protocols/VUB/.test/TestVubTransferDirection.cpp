#include "SimCheck.h"
#include <Protocols/VUB/Requests/Commands.h>
#include <Protocols/VUB/Requests/CrcEngine.h>
#include <Protocols/VUB/Requests/TransferReceiver.h>
#include <Protocols/VUB/Requests/Sender.h>
#include <Protocols/VUB/Requests/Transfer.h>
#include <Protocols/VUB/Requests/Wire.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>

// The transfer engines of each direction, driven by hand. A sender of an upload is fed UPLOAD ASKs and emits UPLOAD PARTs; a receiver of an
// upload is given the tail of its request and emits UPLOAD ASKs, and takes UPLOAD PARTs. Both ignore the packets of the download kinds.


using namespace VUB;
using RequestWire::PartRange;


// The layer's plan as the engines read it: one transfer, a window of 16 parts, 4 ranges in an ask, and packets of 64 bytes.
struct TestPlan {
	static constexpr std::size_t transferCount = 1;
	static constexpr std::size_t transferWindow = 16;
	static constexpr std::size_t askCount = 4;
	static constexpr bool concurrent = false;
	static constexpr bool reorders = true;
	static constexpr uint32 stallAsks = 3;
	static constexpr bool transferCrc = false;
	using TransferCrcType = TransferCrcOf<CrcEngine::bitwise>;
	static constexpr std::size_t largestPacket = 64;
	static constexpr uint32 maxTransferBytes = 1024;
	static constexpr uint16 partBytes = 0;
};


// Two commands: read carries a download (command index 0), and write carries an upload (command index 1).
enum class TestCommand : uint8 {
	read = 0x40,
	write = 0x41
};


enum class TestStatus : uint8 {
	done = 0
};


struct TestRequest {
	uint8 which = 0;
};


namespace VUB {

template<>
struct BodyOf<TestRequest> {
	static consteval auto Layout() {
		return Fields<TestRequest>()
			.Field<&TestRequest::which>();
	}
};

}


using TestCommands = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<TestCommand::read>()
			.Request<TestRequest>()
			.Reply<TestStatus>()
			.Download()
			.TicketTimeoutMs(10000)
			.ReplyTimeoutMs(1000)
		.Command<TestCommand::write>()
			.Request<TestRequest>()
			.Reply<TestStatus>()
			.Upload()
			.TicketTimeoutMs(5000);
}>;


// A source of 48 bytes, counting up from 0x30, with the data tag 0xCAFE.
class TestSource : public ISource {
public:
	uint32 Size() const override {
		return 48;
	}


	uint32 Tag() const override {
		return 0xCAFE;
	}


	ResultStatus Read(uint32 offset, std::span<uint8> bytes) override {
		if (offset > 48 || bytes.size() > 48 - offset) {
			return ResultStatus::outOfRange;
		}

		for (std::size_t index = 0; index < bytes.size(); index++) {
			bytes[index] = static_cast<uint8>(0x30 + offset + index);
		}

		return ResultStatus::ok;
	}
};


// A sink of 64 bytes that keeps what it wrote and the result of its Finish.
class TestSink : public ISink {
public:
	ResultStatus Write(uint32 offset, std::span<const uint8> bytes) override {
		if (offset > written.size() || bytes.size() > written.size() - offset) {
			return ResultStatus::outOfRange;
		}

		for (std::size_t index = 0; index < bytes.size(); index++) {
			written[offset + index] = bytes[index];
		}

		writes++;
		return ResultStatus::ok;
	}


	void Finish(ResultStatus result, uint32 size, Result<uint32> crc) override {
		(void)size;
		(void)crc;
		finished = true;
		finalResult = result;
	}


	std::array<uint8, 64> written{};
	std::size_t writes = 0;
	bool finished = false;
	ResultStatus finalResult = ResultStatus::notAvailable;
};


// The slot of a request on the host: its number, tag and command.
struct TestSlot {
	uint16 number = 0;
	uint8 tag = 0;
	uint8 command = 1;
	uint32 deadlineUs = 0;


	uint8 Peer() const {
		return 0;
	}


	void Settle(ResultStatus status) {
		(void)status;
	}
};


// The host of a receiver: one open request, and a record of the last packet sent.
class TestHost {
public:
	using Slot = TestSlot;
	using PeerArg = uint8;
	using Outbox = uint8;


	Slot* FindOpen(PeerArg peer, uint16 number, uint8 tag) {
		(void)peer;
		return number == slot.number && tag == slot.tag ? &slot : nullptr;
	}


	std::size_t SlotIndexOf(const Slot& found) const {
		(void)found;
		return 0;
	}


	bool IsOpen(std::size_t index) const {
		return index == 0;
	}


	Slot& SlotAt(std::size_t index) {
		(void)index;
		return slot;
	}


	uint32 LossTimeoutUsOf(uint8 command) const {
		(void)command;
		return 1000;
	}


	uint32 DoneTimeoutUsOf(uint8 command) const {
		(void)command;
		return 1000;
	}


	void Settle(std::size_t index, ResultStatus status) {
		(void)index;
		slot.Settle(status);
	}


	ResultStatus Transmit(PeerArg peer, std::span<const uint8> packet, uint8 flags, const Outbox& outbox) {
		(void)peer;
		(void)flags;
		(void)outbox;
		sentCount++;
		sentLength = packet.size();
		for (std::size_t index = 0; index < packet.size() && index < sent.size(); index++) {
			sent[index] = packet[index];
		}

		return ResultStatus::ok;
	}


	TestSlot slot{};
	std::array<uint8, 64> sent{};
	std::size_t sentLength = 0;
	std::size_t sentCount = 0;
};


// The engines of an upload, named once: the macros of the checks take no template arguments with a comma.
using UploadSender = TransferSender<TestPlan, TransferDirection::upload>;
using UploadReceiver = TransferReceiver<TestCommands, TestPlan, TransferDirection::upload>;


// The kinds of each direction: a download uses the download kinds, an upload the upload kinds.
static_assert(AskKindOf(TransferDirection::download) == RequestWire::KindAsk);
static_assert(AskKindOf(TransferDirection::upload) == RequestWire::KindUploadAsk);
static_assert(PartKindOf(TransferDirection::download) == RequestWire::KindPart);
static_assert(PartKindOf(TransferDirection::upload) == RequestWire::KindUploadPart);


// The sender of an upload fills the tail of its request: the source's size, a part size of the room of the packet less the header, the width
// the part count needs, and the data tag. The tail reads back with DecodeUploadTail.
void TestUploadSenderFillsTail() {
	TestSource source;
	UploadSender sender{};
	sender.Begin(source, 0);
	std::array<uint8, 16> tail{};
	Result<std::size_t> length = sender.TailPacket(tail, 24);
	SIM_EXPECT(length.IsOk());
	SIM_EXPECT(length.Value() == RequestWire::UploadTailSize);

	RequestWire::StartFields back{};
	SIM_EXPECT(RequestWire::DecodeUploadTail(std::span<const uint8>(tail.data(), length.Value()), back));
	SIM_EXPECT(back.size == 48);
	SIM_EXPECT(back.partBytes == 16);
	SIM_EXPECT(back.width == 1);
	SIM_EXPECT(back.dataTag == 0xCAFE);
	SIM_EXPECT(!back.hasCrc);
}


// A tail with no room for it is refused, and nothing is filled.
void TestUploadTailNoRoom() {
	TestSource source;
	UploadSender sender{};
	sender.Begin(source, 0);
	std::array<uint8, 4> tail{};
	Result<std::size_t> length = sender.TailPacket(tail, 24);
	SIM_EXPECT(length.IsErr());
	SIM_EXPECT(length.Error() == ResultStatus::invalidParameter);
}


// The sender of an upload takes the UPLOAD ASKs of its receiver, and sends the asked parts as UPLOAD PARTs with the bytes of the source. The
// ask of a download is ignored: the sender queues nothing for it.
void TestUploadSenderEmitsParts() {
	TestSource source;
	UploadSender sender{};
	sender.Begin(source, 0);
	std::array<uint8, 16> tail{};
	Result<std::size_t> length = sender.TailPacket(tail, 24);
	SIM_EXPECT(length.IsOk());

	std::array<uint8, 32> packet{};
	std::array<PartRange, 1> ranges{};
	ranges[0].first = 0;
	ranges[0].length = 3;
	RequestWire::AskFields ask{};
	ask.number = 7;
	ask.tag = 9;
	ask.dataTag = 0xCAFE;
	std::size_t askLength = RequestWire::EncodeUploadAsk(ask, ranges, 1, packet);
	SIM_EXPECT(askLength == 13);

	UploadSender::AskOutcome outcome = UploadSender::AskOutcome::ignored;
	SIM_EXPECT(sender.TakeAsk(std::span<const uint8>(packet.data(), askLength), outcome) == ResultStatus::ok);
	SIM_EXPECT(outcome == UploadSender::AskOutcome::queued);

	std::array<uint8, 32> downloadAsk{};
	std::size_t downloadLength = RequestWire::EncodeAsk(ask, ranges, 1, downloadAsk);
	SIM_EXPECT(sender.TakeAsk(std::span<const uint8>(downloadAsk.data(), downloadLength), outcome) == ResultStatus::ok);
	SIM_EXPECT(outcome == UploadSender::AskOutcome::ignored);

	for (uint32 index = 0; index < 3; index++) {
		std::array<uint8, 32> out{};
		Result<std::size_t> part = sender.PartPacket(7, 9, out);
		SIM_EXPECT(part.IsOk());
		SIM_EXPECT(out[0] == RequestWire::KindUploadPart);

		RequestWire::PartFields fields{};
		std::span<const uint8> bytes;
		SIM_EXPECT(RequestWire::DecodeUploadPart(std::span<const uint8>(out.data(), part.Value()), 1, fields, bytes));
		SIM_EXPECT(fields.number == 7);
		SIM_EXPECT(fields.tag == 9);
		SIM_EXPECT(fields.index == index);
		SIM_EXPECT(bytes.size() == 16);
		SIM_EXPECT(bytes[0] == static_cast<uint8>(0x30 + index * 16));
	}
}


// An upload's sender ignores a packet of its own kind's neighbour, a START, and it refuses no packet by the download rule.
void TestUploadSenderIgnoresOtherKinds() {
	TestSource source;
	UploadSender sender{};
	sender.Begin(source, 0);
	std::array<uint8, 16> start{};
	start[0] = RequestWire::KindStart;
	UploadSender::AskOutcome outcome = UploadSender::AskOutcome::queued;
	SIM_EXPECT(sender.TakeAsk(std::span<const uint8>(start.data(), start.size()), outcome) == ResultStatus::ok);
	SIM_EXPECT(outcome == UploadSender::AskOutcome::ignored);
}


// An upload receiver is started by the tail of its request, not by a START. It then asks for the parts with UPLOAD ASKs, takes the UPLOAD PARTs
// into its sink, and ignores a download PART. Once every part is held, it asks with the done flag.
void TestUploadReceiverAsksAndTakesParts() {
	TestSink sink;
	TestHost host;
	host.slot.number = 7;
	host.slot.tag = 9;
	host.slot.command = 1;
	UploadReceiver receiver{};
	UploadReceiver::Entry* entry = receiver.Free();
	SIM_EXPECT(entry != nullptr);
	entry->Claim(sink);
	entry->Bind(0);

	RequestWire::StartFields start{};
	start.size = 48;
	start.partBytes = 16;
	start.width = 1;
	start.dataTag = 0xCAFE;
	std::array<uint8, 16> tail{};
	SIM_EXPECT(RequestWire::EncodeUploadTail(start, tail) == RequestWire::UploadTailSize);
	SIM_EXPECT(receiver.TakeTail(host, 0, 7, 9, std::span<const uint8>(tail.data(), RequestWire::UploadTailSize)) == ResultStatus::ok);

	receiver.Serve(host, 0, 0);
	SIM_EXPECT(host.sentCount == 1);
	SIM_EXPECT(host.sent[0] == RequestWire::KindUploadAsk);
	SIM_EXPECT(host.sent[9] == 1);
	SIM_EXPECT(host.sent[10] == 0);
	SIM_EXPECT(host.sent[11] == 3);

	std::array<uint8, 32> download{};
	RequestWire::PartFields fields{};
	fields.number = 7;
	fields.tag = 9;
	fields.index = 0;
	std::array<uint8, 16> bytes{};
	for (std::size_t index = 0; index < bytes.size(); index++) {
		bytes[index] = static_cast<uint8>(0x30 + index);
	}

	std::size_t downloadLength = RequestWire::EncodePart(fields, bytes, 1, download);
	SIM_EXPECT(receiver.TakePart(host, 0, std::span<const uint8>(download.data(), downloadLength)) == ResultStatus::ok);
	SIM_EXPECT(sink.writes == 0);

	for (uint32 index = 0; index < 3; index++) {
		std::array<uint8, 32> part{};
		fields.index = index;
		for (std::size_t byte = 0; byte < bytes.size(); byte++) {
			bytes[byte] = static_cast<uint8>(0x30 + index * 16 + byte);
		}

		std::size_t partLength = RequestWire::EncodeUploadPart(fields, bytes, 1, part);
		SIM_EXPECT(partLength != 0);
		SIM_EXPECT(receiver.TakePart(host, 0, std::span<const uint8>(part.data(), partLength)) == ResultStatus::ok);
		receiver.Serve(host, 0, 0);
	}

	SIM_EXPECT(sink.writes == 3);
	SIM_EXPECT(sink.written[0] == 0x30);
	SIM_EXPECT(sink.written[47] == 0x30 + 47);
	SIM_EXPECT(host.sent[0] == RequestWire::KindUploadAsk);
	SIM_EXPECT((host.sent[4] & RequestWire::AskDoneFlag) != 0);
	SIM_EXPECT(host.sentLength == RequestWire::AskHeader);
}


// The tail of a request whose command is a download is dropped, and a tail that does not decode is invalidData.
void TestUploadReceiverDropsOtherCommands() {
	TestSink sink;
	TestHost host;
	host.slot.number = 7;
	host.slot.tag = 9;
	host.slot.command = 0;
	UploadReceiver receiver{};
	UploadReceiver::Entry* entry = receiver.Free();
	entry->Claim(sink);
	entry->Bind(0);

	RequestWire::StartFields start{};
	start.size = 48;
	start.partBytes = 16;
	start.width = 1;
	start.dataTag = 0xCAFE;
	std::array<uint8, 16> tail{};
	RequestWire::EncodeUploadTail(start, tail);
	SIM_EXPECT(receiver.TakeTail(host, 0, 7, 9, std::span<const uint8>(tail.data(), RequestWire::UploadTailSize)) == ResultStatus::ok);
	receiver.Serve(host, 0, 0);
	SIM_EXPECT(host.sentCount == 0);
	SIM_EXPECT(!sink.finished);

	host.slot.command = 1;
	SIM_EXPECT(receiver.TakeTail(host, 0, 7, 9, std::span<const uint8>(tail.data(), 5)) == ResultStatus::invalidData);
}


// A tail the receiver cannot take ends the transfer with that refusal, which the sink gets too and TakeTail returns. Here the part is larger
// than the largest packet of the layer.
void TestUploadReceiverRefusesTail() {
	TestSink sink;
	TestHost host;
	host.slot.number = 7;
	host.slot.tag = 9;
	host.slot.command = 1;
	UploadReceiver receiver{};
	UploadReceiver::Entry* entry = receiver.Free();
	entry->Claim(sink);
	entry->Bind(0);

	RequestWire::StartFields start{};
	start.size = 48;
	start.partBytes = 100;
	start.width = 1;
	start.dataTag = 0xCAFE;
	std::array<uint8, 16> tail{};
	RequestWire::EncodeUploadTail(start, tail);
	ResultStatus refusal = receiver.TakeTail(host, 0, 7, 9, std::span<const uint8>(tail.data(), RequestWire::UploadTailSize));
	SIM_EXPECT(refusal == ResultStatus::invalidParameter);
	SIM_EXPECT(sink.finished);
	SIM_EXPECT(sink.finalResult == ResultStatus::invalidParameter);
	receiver.Serve(host, 0, 0);
	SIM_EXPECT(host.sentCount == 0);
}


// The engines of a download, named once, as the upload engines are.
using DownloadSender = TransferSender<TestPlan, TransferDirection::download>;


// An ASK with the resume flag drops the ranges that the sender queued before it. The download sender queues part 0 of its two parts; a resume
// ASK then asks for part 1 only. The first part the sender sends is part 1, and nothing of the stale range is left in the queue.
void TestDownloadSenderResumeDropsQueuedRanges() {
	TestSource source;
	DownloadSender sender{};
	sender.Begin(source, 0);
	std::array<uint8, 32> start{};
	SIM_EXPECT(sender.StartPacket(7, 9, start).IsOk());
	SIM_EXPECT(sender.partBytes == 24);
	SIM_EXPECT(sender.width == 1);

	std::array<PartRange, 1> ranges{};
	ranges[0].first = 0;
	ranges[0].length = 1;
	RequestWire::AskFields ask{};
	ask.number = 7;
	ask.tag = 9;
	ask.dataTag = 0xCAFE;
	std::array<uint8, 32> packet{};
	std::size_t askLength = RequestWire::EncodeAsk(ask, ranges, sender.width, packet);
	DownloadSender::AskOutcome outcome = DownloadSender::AskOutcome::ignored;
	SIM_EXPECT(sender.TakeAsk(std::span<const uint8>(packet.data(), askLength), outcome) == ResultStatus::ok);
	SIM_EXPECT(outcome == DownloadSender::AskOutcome::queued);
	SIM_EXPECT(sender.queued == 1);

	ranges[0].first = 1;
	ask.flags = RequestWire::AskResumeFlag;
	askLength = RequestWire::EncodeAsk(ask, ranges, sender.width, packet);
	SIM_EXPECT(sender.TakeAsk(std::span<const uint8>(packet.data(), askLength), outcome) == ResultStatus::ok);
	SIM_EXPECT(outcome == DownloadSender::AskOutcome::queued);
	SIM_EXPECT(sender.queued == 1);

	std::array<uint8, 32> out{};
	Result<std::size_t> part = sender.PartPacket(7, 9, out);
	SIM_EXPECT(part.IsOk());
	RequestWire::PartFields fields{};
	std::span<const uint8> bytes;
	SIM_EXPECT(RequestWire::DecodePart(std::span<const uint8>(out.data(), part.Value()), sender.width, fields, bytes));
	SIM_EXPECT(fields.index == 1);
	SIM_EXPECT(bytes.size() == 24);
	SIM_EXPECT(bytes[0] == 0x30 + 24);
	SIM_EXPECT(sender.queued == 0);
}


int main() {
	TestDownloadSenderResumeDropsQueuedRanges();
	TestUploadSenderFillsTail();
	TestUploadTailNoRoom();
	TestUploadSenderEmitsParts();
	TestUploadSenderIgnoresOtherKinds();
	TestUploadReceiverAsksAndTakesParts();
	TestUploadReceiverDropsOtherCommands();
	TestUploadReceiverRefusesTail();
	return SimFinish("TestVubTransferDirection");
}
