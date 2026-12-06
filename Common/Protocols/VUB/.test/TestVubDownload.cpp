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
#include <span>

using namespace VUB;

// The sender of a download, driven through the requests layer alone: a hand-written receiver takes the request, sends its ASK packets
// with EncodeAsk, and pulls the PART packets from Next. The source generates its bytes, so a test can name any part of a large data.
// Every test starts from zero, with its own layer and its own source.


enum class LogCommand : uint8 {
	read = 0x21
};


enum class LogStatus : uint8 {
	done = 0,
	noSuchLog = 1
};


struct LogRead {
	uint8 which = 0;
};


namespace VUB {

template<>
struct BodyOf<LogRead> {
	static consteval auto Layout() {
		return Fields<LogRead>()
			.Field<&LogRead::which>();
	}
};

}


using LogCommands = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<LogCommand::read>()
			.Request<LogRead>()
			.Reply<LogStatus>()
			.Download()
			.TicketTimeoutMs(10000);
}>;


using ReadTicket = VUB::Ticket<LogCommands, LogCommand::read>;


// The tickets the device's handler got, in the order the requests were taken, and how many times each callback ran.
inline std::array<ReadTicket, 4> heldReads{};
inline std::size_t readsSeen = 0;
inline std::size_t cancelsSeen = 0;


void OnRead(ReadTicket ticket, const LogRead& body) {
	(void)body;
	if (readsSeen < heldReads.size()) {
		heldReads[readsSeen] = ticket;
	}

	readsSeen++;
}


// The cancel handler leaves the ticket open, so the layer sends the cancel's own final.
void OnReadCancel(ReadTicket ticket) {
	(void)ticket;
	cancelsSeen++;
}


using ReadHandlers = VUB::Handlers<
	VUB::On<LogCommand::read, &OnRead>,
	VUB::OnCancel<LogCommand::read, &OnReadCancel>>;


// Two tickets, one transfer at a time, parts of 50 bytes, and four asked ranges per transfer.
using Layer = VUB::RequestsOf<LogCommands, ReadHandlers, VUB::RequestsOptions{.tickets = 2, .transfers = 1, .partBytes = 50, .askRanges = 4}>;

// The same, with two asked ranges, so a third range or an ask of three ranges overflows the queue.
using SmallLayer = VUB::RequestsOf<LogCommands, ReadHandlers, VUB::RequestsOptions{.tickets = 1, .transfers = 1, .partBytes = 50, .askRanges = 2}>;

// The part size is not given: a part is the room of the packet that Next is given.
using RoomLayer = VUB::RequestsOf<LogCommands, ReadHandlers, VUB::RequestsOptions{.tickets = 1, .transfers = 1}>;


// The byte at an offset of a generated source.
uint8 PatternByte(uint32 offset) {
	return static_cast<uint8>((offset * 131u + (offset >> 7)) & 0xFFu);
}


// A source that generates its bytes. busyReads makes the next reads busy, and readFails makes every read an I/O error.
class PatternSource : public ISource {
public:
	uint32 busyReads = 0;
	bool readFails = false;
	uint32 size = 0;
	uint32 tag = 0;
	std::size_t reads = 0;


	PatternSource(uint32 sizeBytes, uint32 tagValue) : size(sizeBytes), tag(tagValue) {
	}


	uint32 Size() const override {
		return size;
	}


	uint32 Tag() const override {
		return tag;
	}


	ResultStatus Read(uint32 offset, std::span<uint8> bytes) override {
		if (readFails) {
			return ResultStatus::ioError;
		}

		if (busyReads > 0) {
			busyReads--;
			return ResultStatus::busy;
		}

		if (offset > size || bytes.size() > static_cast<std::size_t>(size - offset)) {
			return ResultStatus::outOfRange;
		}

		for (std::size_t index = 0; index < bytes.size(); index++) {
			bytes[index] = PatternByte(offset + static_cast<uint32>(index));
		}

		reads++;
		return ResultStatus::ok;
	}
};


// The packets the layer's Process sent. Each is kept up to 16 bytes, which is all a FINAL needs.
struct Recorder {
	std::array<std::array<uint8, 16>, 8> packets{};
	std::array<std::size_t, 8> lengths{};
	std::size_t count = 0;
};


ResultStatus RecordSend(void* owner, std::span<const uint8> packet, const Meta&) {
	Recorder* recorder = static_cast<Recorder*>(owner);
	if (recorder->count < recorder->packets.size()) {
		std::size_t length = std::min<std::size_t>(packet.size(), 16);
		for (std::size_t index = 0; index < length; index++) {
			recorder->packets[recorder->count][index] = packet[index];
		}

		recorder->lengths[recorder->count] = packet.size();
	}

	recorder->count++;
	return ResultStatus::ok;
}


// True when the last packet the recorder kept is exactly the expected bytes.
bool LastIs(const Recorder& recorder, std::span<const uint8> expected) {
	if (recorder.count == 0 || recorder.count > recorder.packets.size()) {
		return false;
	}

	const std::size_t last = recorder.count - 1;
	if (recorder.lengths[last] != expected.size()) {
		return false;
	}

	for (std::size_t index = 0; index < expected.size(); index++) {
		if (recorder.packets[last][index] != expected[index]) {
			return false;
		}
	}

	return true;
}


// A REQUEST of the read command: kind, id, number, tag, and the one-byte body.
std::array<uint8, 6> ReadRequest(uint16 number, uint8 tag, uint8 which) {
	return {
		RequestWire::KindRequest,
		static_cast<uint8>(LogCommand::read),
		static_cast<uint8>(number & 0xFFu),
		static_cast<uint8>(number >> 8),
		tag,
		which
	};
}


// A CANCEL of a request: kind, number and tag.
std::array<uint8, 4> CancelOf(uint16 number, uint8 tag) {
	return {RequestWire::KindCancel, static_cast<uint8>(number & 0xFFu), static_cast<uint8>(number >> 8), tag};
}


// An ASK, encoded by the wire's own encoder, with its bytes and length.
struct AskPacket {
	std::array<uint8, 64> bytes{};
	std::size_t length = 0;
};


AskPacket MakeAsk(uint16 number, uint8 tag, uint8 flags, uint32 dataTag, std::span<const RequestWire::PartRange> ranges, uint8 width) {
	AskPacket ask{};
	RequestWire::AskFields fields{};
	fields.number = number;
	fields.tag = tag;
	fields.flags = flags;
	fields.dataTag = dataTag;
	ask.length = RequestWire::EncodeAsk(fields, ranges, width, std::span<uint8>(ask.bytes));
	return ask;
}


// The next bulk packet of the layer, copied into out. Zero means the layer has none this time.
template<typename LayerT>
std::size_t PullPacket(LayerT& layer, Meta& meta, std::span<uint8> out) {
	Result<std::size_t> produced = layer.Next(meta, out);
	if (produced.IsOk()) {
		return produced.Value();
	}

	return 0;
}


// Opens the read request with a number and a tag, and runs the layer's Process so that its handler gets the ticket.
void OpenRead(Layer& layer, Outbox& outbox, uint16 number, uint8 tag) {
	std::array<uint8, 6> request = ReadRequest(number, tag, 0);
	Result<Taken> taken = layer.Take(Meta{}, std::span<const uint8>(request));
	SIM_EXPECT(taken.IsOk());
	layer.Process(0, outbox);
}


// Asks for the ranges of a transfer, and takes the ASK in the layer.
template<typename LayerT>
ResultStatus TakeAsk(LayerT& layer, uint16 number, uint8 tag, uint8 flags, uint32 dataTag, std::span<const RequestWire::PartRange> ranges) {
	AskPacket ask = MakeAsk(number, tag, flags, dataTag, ranges, 3);
	Result<Taken> taken = layer.Take(Meta{}, std::span<const uint8>(ask.bytes.data(), ask.length));
	return taken.IsOk() ? ResultStatus::ok : taken.Error();
}


// Decodes a START from the packet, with the width the transfer uses.
bool DecodeStartOf(std::span<const uint8> packet, RequestWire::StartFields& start) {
	return RequestWire::DecodeStart(packet, start);
}


// Pulls one PART of a width-3 transfer from the layer and checks its header. Returns the index and the bytes after the header through the
// references; false when the layer has no packet.
template<typename LayerT>
bool PullPart(LayerT& layer, uint32& index, std::span<const uint8>& data, std::array<uint8, 64>& out, bool& acknowledged) {
	Meta meta{};
	std::size_t length = PullPacket(layer, meta, std::span<uint8>(out));
	if (length == 0) {
		return false;
	}

	RequestWire::PartFields part{};
	if (!RequestWire::DecodePart(std::span<const uint8>(out.data(), length), 3, part, data)) {
		return false;
	}

	index = part.index;
	acknowledged = (meta.flags & Meta::NoAcknowledgeFlag) == 0;
	return true;
}


// Resets the handler counters and the held tickets for a test.
void ResetReads() {
	readsSeen = 0;
	cancelsSeen = 0;
	for (ReadTicket& ticket : heldReads) {
		ticket = ReadTicket();
	}
}


// The download starts with its START: the size, the part size, the part number width from the largest transfer, and the data tag.
void TestStartCarriesSizeAndWidth() {
	ResetReads();
	Layer layer{};
	Recorder recorder{};
	Outbox outbox(&recorder, &RecordSend, nullptr, nullptr);
	OpenRead(layer, outbox, 7, 3);
	SIM_EXPECT(readsSeen == 1);

	PatternSource source(1048576, 0x5A);
	SIM_EXPECT(heldReads[0].Send(source, LogStatus::done) == ResultStatus::ok);
	SIM_EXPECT(heldReads[0].Open());
	layer.Process(0, outbox);

	std::array<uint8, 64> out{};
	Meta meta{};
	std::size_t length = PullPacket(layer, meta, std::span<uint8>(out));
	SIM_EXPECT(length == RequestWire::StartSize);
	RequestWire::StartFields start{};
	SIM_EXPECT(DecodeStartOf(std::span<const uint8>(out.data(), length), start));
	SIM_EXPECT(start.number == 7 && start.tag == 3);
	SIM_EXPECT(start.size == 1048576);
	SIM_EXPECT(start.partBytes == 50);
	SIM_EXPECT(start.width == 3);
	SIM_EXPECT(start.dataTag == 0x5A);
	SIM_EXPECT(!start.hasCrc);
	SIM_EXPECT(PullPacket(layer, meta, std::span<uint8>(out)) == 0);
}


// Every kind of range in one ask: a single part, a run of parts, and the short last part of the data. Each part comes with its bytes.
void TestRangeKindsSendTheirParts() {
	ResetReads();
	Layer layer{};
	Recorder recorder{};
	Outbox outbox(&recorder, &RecordSend, nullptr, nullptr);
	OpenRead(layer, outbox, 8, 4);
	PatternSource source(1010, 0x11);
	SIM_EXPECT(heldReads[0].Send(source, LogStatus::done) == ResultStatus::ok);
	layer.Process(0, outbox);

	std::array<uint8, 64> out{};
	Meta start{};
	SIM_EXPECT(PullPacket(layer, start, std::span<uint8>(out)) == RequestWire::StartSize);

	std::array<RequestWire::PartRange, 3> ranges{{{0, 1}, {5, 3}, {20, 1}}};
	SIM_EXPECT(TakeAsk(layer, 8, 4, 0, 0x11, std::span<const RequestWire::PartRange>(ranges)) == ResultStatus::ok);

	const std::array<uint32, 5> expected{0, 5, 6, 7, 20};
	for (uint32 wanted : expected) {
		uint32 index = 0;
		std::span<const uint8> data;
		bool acknowledged = true;
		SIM_EXPECT(PullPart(layer, index, data, out, acknowledged));
		SIM_EXPECT(index == wanted);
		SIM_EXPECT(!acknowledged);
		const std::size_t bytes = wanted == 20 ? 10 : 50;
		SIM_EXPECT(data.size() == bytes);
		bool same = data.size() == bytes;
		for (std::size_t byte = 0; same && byte < bytes; byte++) {
			same = data[byte] == PatternByte(wanted * 50u + static_cast<uint32>(byte));
		}

		SIM_EXPECT(same);
	}

	uint32 none = 0;
	std::span<const uint8> noData;
	bool noAck = true;
	SIM_EXPECT(!PullPart(layer, none, noData, out, noAck));
}


// A queue of two ranges takes an ask of two; a third range overflows it, and that ask is dropped whole. An ask of three ranges is dropped
// too, as is an ask that names a part past the data.
void TestAskQueueOverflowIsDropped() {
	ResetReads();
	SmallLayer layer{};
	Recorder recorder{};
	Outbox outbox(&recorder, &RecordSend, nullptr, nullptr);
	std::array<uint8, 6> request = ReadRequest(9, 5, 0);
	SIM_EXPECT(layer.Take(Meta{}, std::span<const uint8>(request)).IsOk());
	layer.Process(0, outbox);
	PatternSource source(1010, 0x22);
	SIM_EXPECT(heldReads[0].Send(source, LogStatus::done) == ResultStatus::ok);
	layer.Process(0, outbox);
	std::array<uint8, 64> out{};
	Meta meta{};
	SIM_EXPECT(PullPacket(layer, meta, std::span<uint8>(out)) == RequestWire::StartSize);

	std::array<RequestWire::PartRange, 2> first{{{0, 1}, {2, 1}}};
	SIM_EXPECT(TakeAsk(layer, 9, 5, 0, 0x22, std::span<const RequestWire::PartRange>(first)) == ResultStatus::ok);

	std::array<RequestWire::PartRange, 1> overflow{{{4, 1}}};
	SIM_EXPECT(TakeAsk(layer, 9, 5, 0, 0x22, std::span<const RequestWire::PartRange>(overflow)) == ResultStatus::ok);

	std::array<RequestWire::PartRange, 3> three{{{6, 1}, {7, 1}, {8, 1}}};
	SIM_EXPECT(TakeAsk(layer, 9, 5, 0, 0x22, std::span<const RequestWire::PartRange>(three)) == ResultStatus::ok);

	std::array<RequestWire::PartRange, 1> past{{{500, 1}}};
	SIM_EXPECT(TakeAsk(layer, 9, 5, 0, 0x22, std::span<const RequestWire::PartRange>(past)) == ResultStatus::ok);

	uint32 index = 0;
	std::span<const uint8> data;
	bool acknowledged = true;
	SIM_EXPECT(PullPart(layer, index, data, out, acknowledged) && index == 0);
	SIM_EXPECT(PullPart(layer, index, data, out, acknowledged) && index == 2);
	SIM_EXPECT(!PullPart(layer, index, data, out, acknowledged));
}


// A busy source sends nothing this time, and the same part goes out at the next pull.
void TestBusySourceTriesThePartAgain() {
	ResetReads();
	Layer layer{};
	Recorder recorder{};
	Outbox outbox(&recorder, &RecordSend, nullptr, nullptr);
	OpenRead(layer, outbox, 10, 6);
	PatternSource source(1000, 0x33);
	SIM_EXPECT(heldReads[0].Send(source, LogStatus::done) == ResultStatus::ok);
	layer.Process(0, outbox);
	std::array<uint8, 64> out{};
	Meta start{};
	SIM_EXPECT(PullPacket(layer, start, std::span<uint8>(out)) == RequestWire::StartSize);

	std::array<RequestWire::PartRange, 1> ranges{{{0, 2}}};
	SIM_EXPECT(TakeAsk(layer, 10, 6, 0, 0x33, std::span<const RequestWire::PartRange>(ranges)) == ResultStatus::ok);

	source.busyReads = 1;
	uint32 index = 0;
	std::span<const uint8> data;
	bool acknowledged = true;
	SIM_EXPECT(!PullPart(layer, index, data, out, acknowledged));
	SIM_EXPECT(PullPart(layer, index, data, out, acknowledged) && index == 0);
	SIM_EXPECT(data[0] == PatternByte(0));
	SIM_EXPECT(PullPart(layer, index, data, out, acknowledged) && index == 1);
}


// The source's tag changes under the transfer: the next ASK ends it with the data-changed final, and nothing more is sent.
void TestTagChangeEndsWithDataChanged() {
	ResetReads();
	Layer layer{};
	Recorder recorder{};
	Outbox outbox(&recorder, &RecordSend, nullptr, nullptr);
	OpenRead(layer, outbox, 11, 7);
	PatternSource source(1000, 0x44);
	SIM_EXPECT(heldReads[0].Send(source, LogStatus::done) == ResultStatus::ok);
	layer.Process(0, outbox);
	std::array<uint8, 64> out{};
	Meta start{};
	SIM_EXPECT(PullPacket(layer, start, std::span<uint8>(out)) == RequestWire::StartSize);

	std::array<RequestWire::PartRange, 1> ranges{{{0, 1}}};
	SIM_EXPECT(TakeAsk(layer, 11, 7, 0, 0x44, std::span<const RequestWire::PartRange>(ranges)) == ResultStatus::ok);
	uint32 index = 0;
	std::span<const uint8> data;
	bool acknowledged = true;
	SIM_EXPECT(PullPart(layer, index, data, out, acknowledged) && index == 0);

	source.tag = 0x45;
	std::array<RequestWire::PartRange, 1> again{{{1, 1}}};
	SIM_EXPECT(TakeAsk(layer, 11, 7, 0, 0x44, std::span<const RequestWire::PartRange>(again)) == ResultStatus::ok);
	SIM_EXPECT(!PullPart(layer, index, data, out, acknowledged));

	layer.Process(0, outbox);
	const std::array<uint8, 5> dataChanged{RequestWire::KindFinal, 11, 0, 7, RequestWire::CodeDataChanged};
	SIM_EXPECT(LastIs(recorder, std::span<const uint8>(dataChanged)));
	SIM_EXPECT(!heldReads[0].Open());
}


// A transfer that the receiver does not ask for ends at its deadline with the timeout final. Each ASK re-arms the deadline.
void TestDeadlineEndsWithTimeout() {
	ResetReads();
	Layer layer{};
	Recorder recorder{};
	Outbox outbox(&recorder, &RecordSend, nullptr, nullptr);
	OpenRead(layer, outbox, 12, 8);
	PatternSource source(1000, 0x55);
	SIM_EXPECT(heldReads[0].Send(source, LogStatus::done) == ResultStatus::ok);
	layer.Process(0, outbox);
	std::array<uint8, 64> out{};
	Meta start{};
	SIM_EXPECT(PullPacket(layer, start, std::span<uint8>(out)) == RequestWire::StartSize);

	layer.Process(9000u * 1000u, outbox);
	std::array<RequestWire::PartRange, 1> ranges{{{0, 1}}};
	SIM_EXPECT(TakeAsk(layer, 12, 8, 0, 0x55, std::span<const RequestWire::PartRange>(ranges)) == ResultStatus::ok);
	layer.Process(9000u * 1000u, outbox);
	layer.Process(18000u * 1000u, outbox);
	SIM_EXPECT(recorder.count == 0);
	SIM_EXPECT(heldReads[0].Open());

	layer.Process(19000u * 1000u, outbox);
	const std::array<uint8, 5> timeout{RequestWire::KindFinal, 12, 0, 8, RequestWire::CodeTimeout};
	SIM_EXPECT(LastIs(recorder, std::span<const uint8>(timeout)));
	SIM_EXPECT(cancelsSeen == 1);
	SIM_EXPECT(!heldReads[0].Open());
}


// The receiver has every part and asks with the done flag: the final carries the status, and the transfer is over.
void TestAskDoneSendsTheFinal() {
	ResetReads();
	Layer layer{};
	Recorder recorder{};
	Outbox outbox(&recorder, &RecordSend, nullptr, nullptr);
	OpenRead(layer, outbox, 13, 9);
	PatternSource source(100, 0x66);
	SIM_EXPECT(heldReads[0].Send(source, LogStatus::done) == ResultStatus::ok);
	layer.Process(0, outbox);
	std::array<uint8, 64> out{};
	Meta start{};
	SIM_EXPECT(PullPacket(layer, start, std::span<uint8>(out)) == RequestWire::StartSize);

	std::array<RequestWire::PartRange, 1> ranges{{{0, 2}}};
	SIM_EXPECT(TakeAsk(layer, 13, 9, 0, 0x66, std::span<const RequestWire::PartRange>(ranges)) == ResultStatus::ok);
	uint32 index = 0;
	std::span<const uint8> data;
	bool acknowledged = true;
	SIM_EXPECT(PullPart(layer, index, data, out, acknowledged) && index == 0);
	SIM_EXPECT(PullPart(layer, index, data, out, acknowledged) && index == 1);

	SIM_EXPECT(TakeAsk(layer, 13, 9, RequestWire::AskDoneFlag, 0x66, std::span<const RequestWire::PartRange>()) == ResultStatus::ok);
	layer.Process(0, outbox);
	const std::array<uint8, 6> done{RequestWire::KindFinal, 13, 0, 9, RequestWire::CodeOk, static_cast<uint8>(LogStatus::done)};
	SIM_EXPECT(LastIs(recorder, std::span<const uint8>(done)));
	SIM_EXPECT(!heldReads[0].Open());
	SIM_EXPECT(!PullPart(layer, index, data, out, acknowledged));
}


// A part number of three bytes: a 4 MiB source in 50-byte parts has parts past 65535, and the width carries them.
void TestThreeBytePartNumber() {
	ResetReads();
	Layer layer{};
	Recorder recorder{};
	Outbox outbox(&recorder, &RecordSend, nullptr, nullptr);
	OpenRead(layer, outbox, 14, 10);
	PatternSource source(4194304, 0x77);
	SIM_EXPECT(heldReads[0].Send(source, LogStatus::done) == ResultStatus::ok);
	layer.Process(0, outbox);
	std::array<uint8, 64> out{};
	Meta start{};
	SIM_EXPECT(PullPacket(layer, start, std::span<uint8>(out)) == RequestWire::StartSize);

	std::array<RequestWire::PartRange, 1> ranges{{{70000, 1}}};
	SIM_EXPECT(TakeAsk(layer, 14, 10, 0, 0x77, std::span<const RequestWire::PartRange>(ranges)) == ResultStatus::ok);
	uint32 index = 0;
	std::span<const uint8> data;
	bool acknowledged = true;
	SIM_EXPECT(PullPart(layer, index, data, out, acknowledged) && index == 70000);
	SIM_EXPECT(data.size() == 50 && data[0] == PatternByte(3500000u));
}


// The sender's refusals: a second Send on a sending ticket is notAvailable, a status of 0xF0 or more and a source over the largest transfer
// are invalidParameter, and a second transfer while the layer's one transfer runs is busy.
void TestSendRefusals() {
	ResetReads();
	Layer layer{};
	Recorder recorder{};
	Outbox outbox(&recorder, &RecordSend, nullptr, nullptr);
	std::array<uint8, 6> first = ReadRequest(15, 11, 0);
	std::array<uint8, 6> second = ReadRequest(16, 12, 0);
	SIM_EXPECT(layer.Take(Meta{}, std::span<const uint8>(first)).IsOk());
	SIM_EXPECT(layer.Take(Meta{}, std::span<const uint8>(second)).IsOk());
	layer.Process(0, outbox);
	SIM_EXPECT(readsSeen == 2);

	PatternSource source(1000, 0x88);
	PatternSource other(1000, 0x89);
	PatternSource large(16u * 1024u * 1024u + 1u, 0x8A);
	SIM_EXPECT(heldReads[0].Send(source, LogStatus::done) == ResultStatus::ok);
	SIM_EXPECT(heldReads[0].Send(other, LogStatus::done) == ResultStatus::notAvailable);
	SIM_EXPECT(heldReads[1].Send(source, static_cast<LogStatus>(0xF0)) == ResultStatus::invalidParameter);
	SIM_EXPECT(heldReads[1].Send(large, LogStatus::done) == ResultStatus::invalidParameter);
	SIM_EXPECT(heldReads[1].Send(other, LogStatus::done) == ResultStatus::busy);
}


// The handler finishes its ticket after Send: the transfer stops, the source is released, and the final carries the given status.
void TestFinishAfterSendStopsTheTransfer() {
	ResetReads();
	Layer layer{};
	Recorder recorder{};
	Outbox outbox(&recorder, &RecordSend, nullptr, nullptr);
	OpenRead(layer, outbox, 17, 13);
	PatternSource source(1000, 0x99);
	SIM_EXPECT(heldReads[0].Send(source, LogStatus::done) == ResultStatus::ok);
	SIM_EXPECT(heldReads[0].Finish(LogStatus::noSuchLog) == ResultStatus::ok);
	layer.Process(0, outbox);
	const std::array<uint8, 6> finished{RequestWire::KindFinal, 17, 0, 13, RequestWire::CodeOk, static_cast<uint8>(LogStatus::noSuchLog)};
	SIM_EXPECT(LastIs(recorder, std::span<const uint8>(finished)));
	std::array<uint8, 64> out{};
	Meta meta{};
	SIM_EXPECT(PullPacket(layer, meta, std::span<uint8>(out)) == 0);
}


// A cancel of the download ends it: the cancel handler runs, and the ticket's final is the cancelled code.
void TestCancelEndsTheTransfer() {
	ResetReads();
	Layer layer{};
	Recorder recorder{};
	Outbox outbox(&recorder, &RecordSend, nullptr, nullptr);
	OpenRead(layer, outbox, 18, 14);
	PatternSource source(1000, 0xAA);
	SIM_EXPECT(heldReads[0].Send(source, LogStatus::done) == ResultStatus::ok);
	layer.Process(0, outbox);
	std::array<uint8, 4> cancel = CancelOf(18, 14);
	SIM_EXPECT(layer.Take(Meta{}, std::span<const uint8>(cancel)).IsOk());
	layer.Process(0, outbox);
	SIM_EXPECT(cancelsSeen == 1);
	const std::array<uint8, 5> cancelled{RequestWire::KindFinal, 18, 0, 14, RequestWire::CodeCancelled};
	SIM_EXPECT(LastIs(recorder, std::span<const uint8>(cancelled)));
}


// With no part size given, a part is the room of the packet Next is given, less the part's header: here 40 bytes less 8 is 32.
void TestDefaultPartIsTheRoomOfThePacket() {
	ResetReads();
	RoomLayer layer{};
	Recorder recorder{};
	Outbox outbox(&recorder, &RecordSend, nullptr, nullptr);
	std::array<uint8, 6> request = ReadRequest(19, 15, 0);
	SIM_EXPECT(layer.Take(Meta{}, std::span<const uint8>(request)).IsOk());
	layer.Process(0, outbox);
	PatternSource source(1000, 0xBB);
	SIM_EXPECT(heldReads[0].Send(source, LogStatus::done) == ResultStatus::ok);
	layer.Process(0, outbox);

	std::array<uint8, 40> out{};
	Meta meta{};
	std::size_t length = PullPacket(layer, meta, std::span<uint8>(out));
	SIM_EXPECT(length == RequestWire::StartSize);
	RequestWire::StartFields start{};
	SIM_EXPECT(DecodeStartOf(std::span<const uint8>(out.data(), length), start));
	SIM_EXPECT(start.partBytes == 32);

	std::array<RequestWire::PartRange, 1> ranges{{{0, 1}}};
	AskPacket ask = MakeAsk(19, 15, 0, 0xBB, std::span<const RequestWire::PartRange>(ranges), start.width);
	SIM_EXPECT(layer.Take(Meta{}, std::span<const uint8>(ask.bytes.data(), ask.length)).IsOk());
	std::size_t partLength = PullPacket(layer, meta, std::span<uint8>(out));
	SIM_EXPECT(partLength == RequestWire::PartHeader + start.width + 32);
}


// A download of one mebibyte in 50-byte parts. The receiver asks for 200 parts at a time, pulls them all, and writes each part at its
// offset; the sink then holds the whole data, and the transfer ends with the done ask.
inline std::array<uint8, 1048576> received{};


void TestOneMebibyteInFiftyByteParts() {
	ResetReads();
	Layer layer{};
	Recorder recorder{};
	Outbox outbox(&recorder, &RecordSend, nullptr, nullptr);
	OpenRead(layer, outbox, 20, 16);
	PatternSource source(1048576, 0xCC);
	SIM_EXPECT(heldReads[0].Send(source, LogStatus::done) == ResultStatus::ok);
	layer.Process(0, outbox);
	std::array<uint8, 64> out{};
	Meta start{};
	SIM_EXPECT(PullPacket(layer, start, std::span<uint8>(out)) == RequestWire::StartSize);

	const uint32 parts = 20972;
	uint32 next = 0;
	std::size_t pulled = 0;
	while (next < parts) {
		uint32 length = std::min<uint32>(200, parts - next);
		std::array<RequestWire::PartRange, 1> ranges{{{next, static_cast<uint16>(length)}}};
		SIM_EXPECT(TakeAsk(layer, 20, 16, 0, 0xCC, std::span<const RequestWire::PartRange>(ranges)) == ResultStatus::ok);
		for (uint32 count = 0; count < length; count++) {
			uint32 index = 0;
			std::span<const uint8> data;
			bool acknowledged = true;
			if (!PullPart(layer, index, data, out, acknowledged)) {
				break;
			}

			pulled++;
			const std::size_t at = static_cast<std::size_t>(index) * 50u;
			for (std::size_t byte = 0; byte < data.size(); byte++) {
				received[at + byte] = data[byte];
			}
		}

		next += length;
	}

	SIM_EXPECT(pulled == parts);
	bool same = true;
	for (std::size_t byte = 0; same && byte < received.size(); byte++) {
		same = received[byte] == PatternByte(static_cast<uint32>(byte));
	}

	SIM_EXPECT(same);
	SIM_EXPECT(TakeAsk(layer, 20, 16, RequestWire::AskDoneFlag, 0xCC, std::span<const RequestWire::PartRange>()) == ResultStatus::ok);
	layer.Process(0, outbox);
	const std::array<uint8, 6> done{RequestWire::KindFinal, 20, 0, 16, RequestWire::CodeOk, static_cast<uint8>(LogStatus::done)};
	SIM_EXPECT(LastIs(recorder, std::span<const uint8>(done)));
}


// A layer with downloads makes bulk packets; the downloads are the bulk, so the stack asks it for them.
void TestDownloadLayerMakesBulk() {
	SIM_EXPECT(Layer::makesBulk);
	SIM_EXPECT(RoomLayer::makesBulk);
}


int main() {
	TestDownloadLayerMakesBulk();
	TestStartCarriesSizeAndWidth();
	TestRangeKindsSendTheirParts();
	TestAskQueueOverflowIsDropped();
	TestBusySourceTriesThePartAgain();
	TestTagChangeEndsWithDataChanged();
	TestDeadlineEndsWithTimeout();
	TestAskDoneSendsTheFinal();
	TestThreeBytePartNumber();
	TestSendRefusals();
	TestFinishAfterSendStopsTheTransfer();
	TestCancelEndsTheTransfer();
	TestDefaultPartIsTheRoomOfThePacket();
	TestOneMebibyteInFiftyByteParts();
	return SimFinish("TestVubDownload");
}
