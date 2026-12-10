#include "SimCheck.h"
#include <Protocols/VUB/Outbox.h>
#include <Protocols/VUB/Requests.h>
#include <Protocols/VUB/Requests/Transfer.h>
#include <Protocols/VUB/Requests/Wire.h>
#include <Utilities/Checksum/CRC/Engine/CrcSlicing.h>
#include <Utilities/Checksum/CRC/Engine/CrcTable.h>
#include <Utilities/Checksum/CRC/Preset/Crc32IsoHdlc.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <limits>
#include <span>
#include <type_traits>

using namespace VUB;

// The CRC-32 of a transfer (RequestsOptions::transferCrc), driven through the requests layer alone. A download's sender is a responder with a
// ticket; its receiver is a requester. An upload's receiver is a responder with a ticket, and the test plays the requester. The data is 200 bytes
// in parts of 50, so a transfer has four parts. Each test starts from zero.


enum class CrcCommand : uint8 {
	read = 0x61,
	write = 0x62
};


enum class CrcStatus : uint8 {
	done = 0
};


struct CrcRead {
	uint8 which = 0;
};


namespace VUB {

template<>
struct BodyOf<CrcRead> {
	static consteval auto Layout() {
		return Fields<CrcRead>()
			.Field<&CrcRead::which>();
	}
};

}


using CrcCommands = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<CrcCommand::read>()
			.Request<CrcRead>()
			.Reply<CrcStatus>()
			.Download()
			.TicketTimeoutMs(10000)
			.ReplyTimeoutMs(1000)
		.Command<CrcCommand::write>()
			.Request<CrcRead>()
			.Reply<CrcStatus>()
			.Upload()
			.TicketTimeoutMs(10000)
			.ReplyTimeoutMs(1000);
}>;


using CrcTicket = VUB::Ticket<CrcCommands, CrcCommand::read>;
using CrcWriteTicket = VUB::Ticket<CrcCommands, CrcCommand::write>;


inline CrcTicket heldRead{};
inline CrcWriteTicket heldWrite{};


void OnCrcRead(CrcTicket ticket, const CrcRead& body) {
	(void)body;
	heldRead = ticket;
}


// The sink the upload handler receives into, and the result of its Receive.
inline VUB::ISink* uploadSink = nullptr;
inline ResultStatus uploadReceive = ResultStatus::notAvailable;


void OnCrcWrite(CrcWriteTicket ticket, const CrcRead& body) {
	(void)body;
	heldWrite = ticket;
	uploadReceive = ticket.Receive(*uploadSink, CrcStatus::done);
}


using CrcDeviceHandlers = VUB::Handlers<
	VUB::On<CrcCommand::read, &OnCrcRead>,
	VUB::On<CrcCommand::write, &OnCrcWrite>>;


// The download's receiver of the tests: a requester with two open requests and one transfer.
using CrcDevice = VUB::RequestsOf<CrcCommands, CrcDeviceHandlers, RequestsOptions{.tickets = 1, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferCrc = true}>;

using CrcReceiver = VUB::RequestsOf<CrcCommands, VUB::Handlers<>, RequestsOptions{.open = 2, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferWindow = 16, .transferCrc = true}>;

// The upload's receiver: a responder with one ticket and one transfer.
using CrcUploadReceiver = VUB::RequestsOf<CrcCommands, CrcDeviceHandlers, RequestsOptions{.tickets = 1, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferWindow = 16, .transferCrc = true}>;


// The same layer as the receiver of the tests, without the engine option, keeps the bitwise CRC type of the Crc32IsoHdlc preset, as it did before
// the option. With the table engine the plan names the table engine's CRC type of the same parameters.
static_assert(std::is_same_v<RequestsPlan<CrcCommands, VUB::Handlers<>, RequestsOptions{.open = 2, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferWindow = 16, .transferCrc = true}>::TransferCrcType, Checksum::Crc32IsoHdlc>);
static_assert(std::is_same_v<RequestsPlan<CrcCommands, VUB::Handlers<>, RequestsOptions{.open = 2, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferWindow = 16, .transferCrc = true, .transferCrcEngine = CrcEngine::table}>::TransferCrcType, Checksum::Crc32IsoHdlc::With<Checksum::CrcTable>>);
static_assert(std::is_same_v<RequestsPlan<CrcCommands, VUB::Handlers<>, RequestsOptions{.open = 2, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferWindow = 16, .transferCrc = true, .transferCrcEngine = CrcEngine::slicing}>::TransferCrcType, Checksum::Crc32IsoHdlc::With<Checksum::CrcSlicing>>);


// The final handler of the requests of the tests: the calls and the last result it was given.
inline std::size_t finalCalls = 0;
inline ResultStatus finalResult = ResultStatus::notAvailable;


void OnCrcFinal(const VUB::Final<CrcStatus, VUB::NoBody>& reply) {
	finalCalls++;
	finalResult = reply.result;
}


// Sends a download of the read command with the sink, through the receiver's handle.
Result<RequestId> SendRead(CrcReceiver::Handle& handle, ISink& sink) {
	return handle.Send<CrcCommand::read, &OnCrcFinal>(CrcRead{0}, sink);
}


// The byte of the data at an offset.
uint8 CrcDataByte(uint32 offset) {
	return static_cast<uint8>((offset * 131u + (offset >> 7)) & 0xFFu);
}


// The CRC-32 of the first size bytes of the data, from the checksum the wire uses.
uint32 WholeCrc(uint32 size) {
	std::array<uint8, 256> data{};
	for (uint32 index = 0; index < size; index++) {
		data[index] = CrcDataByte(index);
	}

	return static_cast<uint32>(Checksum::Crc32IsoHdlc::Calculate(std::span<const uint8>(data.data(), size)));
}


// The packets the layer sent, each kept up to 64 bytes.
struct CrcWireLog {
	std::array<std::array<uint8, 64>, 32> packets{};
	std::array<std::size_t, 32> lengths{};
	std::size_t count = 0;
};


ResultStatus RecordCrcWire(void* owner, std::span<const uint8> packet, const Meta&) {
	CrcWireLog* log = static_cast<CrcWireLog*>(owner);
	if (log->count < log->packets.size()) {
		std::size_t length = std::min<std::size_t>(packet.size(), 64);
		for (std::size_t index = 0; index < length; index++) {
			log->packets[log->count][index] = packet[index];
		}

		log->lengths[log->count] = packet.size();
	}

	log->count++;
	return ResultStatus::ok;
}


// The last packet the log holds. With no packet, a zero-filled span of noPacketBytes: it is never a valid kind, so a check on it fails, and a
// test that indexes it does not read past an empty span.
std::span<const uint8> LastPacket(const CrcWireLog& log) {
	static constexpr std::size_t noPacketBytes = 64;
	static constexpr std::array<uint8, noPacketBytes> noPacket{};
	if (log.count == 0 || log.count > log.packets.size()) {
		return std::span<const uint8>(noPacket.data(), noPacket.size());
	}

	const std::size_t last = log.count - 1;
	return std::span<const uint8>(log.packets[last].data(), log.lengths[last]);
}


// Runs the receiver's Process until the ask that says done has gone out. A read back takes a Process per part, so one Process is not always enough.
template<typename LayerT, typename OutboxT>
void ProcessUntilDone(LayerT& layer, const OutboxT& outbox, const CrcWireLog& log) {
	for (uint32 step = 0; step < 16; step++) {
		layer.Process(1000u + step, outbox);
		std::span<const uint8> last = LastPacket(log);
		if (last.size() >= RequestWire::AskHeader && last[0] == RequestWire::KindAsk && (last[4] & RequestWire::AskDoneFlag) != 0) {
			return;
		}
	}
}


// A sink of an upload or a download that keeps the data at its offsets. It can answer ReadBack with a stored byte flipped at corruptOffset, or
// answer notSupported when readBackSupported is false. It counts the ReadBack calls at each offset, and it keeps the result and the CRC of its
// Finish.
class CrcSink : public VUB::ISink {
public:
	std::array<uint8, 256> data{};
	std::array<uint8, 256> readBacksAt{};
	bool readBackSupported = true;
	std::size_t corruptOffset = std::numeric_limits<std::size_t>::max();
	std::size_t finishes = 0;
	ResultStatus finalSinkResult = ResultStatus::notAvailable;
	Result<uint32> finalSinkCrc = ResultStatus::notSupported;


	ResultStatus Write(uint32 offset, std::span<const uint8> bytes) override {
		for (std::size_t index = 0; index < bytes.size(); index++) {
			data[offset + index] = bytes[index];
		}

		return ResultStatus::ok;
	}


	ResultStatus ReadBack(uint32 offset, std::span<uint8> bytes) override {
		if (!readBackSupported) {
			return ResultStatus::notSupported;
		}

		// An empty read is the receiver's probe of the sink, not a read of a part, so it is not counted.
		if (!bytes.empty()) {
			readBacksAt[offset]++;
		}

		for (std::size_t index = 0; index < bytes.size(); index++) {
			bytes[index] = data[offset + index];
		}

		if (corruptOffset == offset && !bytes.empty()) {
			bytes[0] = static_cast<uint8>(bytes[0] ^ 0x5Au);
		}

		return ResultStatus::ok;
	}


	void Finish(ResultStatus result, uint32 size, Result<uint32> crc) override {
		(void)size;
		finishes++;
		finalSinkResult = result;
		finalSinkCrc = crc;
	}
};


// A source of the device's data, with a tag and an optional known CRC. Each Read is counted, and a busy answer comes on every busyEvery-th call.
class CrcSource : public VUB::ISource {
public:
	CrcSource(uint32 sizeBytes, bool knownCrc) : size(sizeBytes), known(knownCrc) {
	}


	uint32 Size() const override {
		return size;
	}


	uint32 Tag() const override {
		return 0x2A;
	}


	Result<uint32> Crc32() const override {
		if (!known) {
			return ResultStatus::notSupported;
		}

		return WholeCrc(size);
	}


	ResultStatus Read(uint32 offset, std::span<uint8> bytes) override {
		const std::size_t call = reads;
		reads++;
		if (busyEvery > 0 && call % busyEvery == busyEvery - 1) {
			return ResultStatus::busy;
		}

		if (offset > size || bytes.size() > static_cast<std::size_t>(size - offset)) {
			return ResultStatus::outOfRange;
		}

		for (std::size_t index = 0; index < bytes.size(); index++) {
			bytes[index] = CrcDataByte(offset + static_cast<uint32>(index));
		}

		return ResultStatus::ok;
	}


	std::size_t reads = 0;
	std::size_t busyEvery = 0;


private:
	uint32 size = 0;
	bool known = false;
};


// The identity of a request: the number and the tag its packets carry.
struct CrcSession {
	uint16 number = 0;
	uint8 tag = 0;
};


// Takes a REQUEST of the read command with a body of zero, from the peer, and runs the layer's Process, which runs the handler.
template<typename LayerT, typename OutboxT>
bool OpenRead(LayerT& layer, const CrcSession& session, const OutboxT& outbox) {
	std::array<uint8, 6> packet{};
	packet[0] = RequestWire::KindRequest;
	packet[1] = static_cast<uint8>(CrcCommand::read);
	PutLe16(packet.data() + 2, session.number);
	packet[4] = session.tag;
	packet[5] = 0;
	const bool taken = layer.Take(Meta{}, std::span<const uint8>(packet.data(), packet.size())).IsOk();
	layer.Process(0u, outbox);
	return taken;
}


// Takes a REQUEST of the write command, with the body and the START tail of an upload, and runs the layer's Process, which runs the handler.
// The tail carries the CRC when hasCrc.
template<typename LayerT, typename OutboxT>
bool OpenWrite(LayerT& layer, const OutboxT& outbox, const CrcSession& session, uint32 size, uint32 dataTag, bool hasCrc, uint32 crc) {
	RequestWire::StartFields start{};
	start.size = size;
	start.partBytes = 50;
	start.width = 3;
	start.dataTag = dataTag;
	start.hasCrc = hasCrc;
	start.crc = crc;
	std::array<uint8, 6 + RequestWire::UploadTailCrcSize> packet{};
	packet[0] = RequestWire::KindRequest;
	packet[1] = static_cast<uint8>(CrcCommand::write);
	PutLe16(packet.data() + 2, session.number);
	packet[4] = session.tag;
	packet[5] = 0;
	const std::size_t tailLength = RequestWire::EncodeUploadTail(start, std::span<uint8>(packet.data() + 6, RequestWire::UploadTailCrcSize));
	const bool taken = tailLength > 0 && layer.Take(Meta{}, std::span<const uint8>(packet.data(), 6 + tailLength)).IsOk();
	layer.Process(0u, outbox);
	return taken;
}


// The ASK bytes of the given ranges with the given flags: the count, then first (3 bytes) and length (2 bytes) of each range.
std::array<uint8, RequestWire::AskHeader + 4 * 5> CrcAskBytes(const CrcSession& session, uint8 kind, uint8 flags, uint32 dataTag, const std::array<RequestWire::PartRange, 4>& ranges, std::size_t count) {
	std::array<uint8, RequestWire::AskHeader + 4 * 5> bytes{};
	bytes[0] = kind;
	PutLe16(bytes.data() + 1, session.number);
	bytes[3] = session.tag;
	bytes[4] = flags;
	PutLe32(bytes.data() + 5, dataTag);
	bytes[9] = static_cast<uint8>(count);
	for (std::size_t index = 0; index < count; index++) {
		const std::size_t at = RequestWire::AskHeader + index * 5;
		bytes[at] = static_cast<uint8>(ranges[index].first & 0xFFu);
		bytes[at + 1] = static_cast<uint8>((ranges[index].first >> 8) & 0xFFu);
		bytes[at + 2] = static_cast<uint8>((ranges[index].first >> 16) & 0xFFu);
		bytes[at + 3] = static_cast<uint8>(ranges[index].length & 0xFFu);
		bytes[at + 4] = static_cast<uint8>(ranges[index].length >> 8);
	}

	return bytes;
}


// The ASK bytes of a download's receiver, with the data tag of the source.
template<typename LayerT>
bool TakeDownloadAsk(LayerT& layer, const CrcSession& session, uint8 flags, const std::array<RequestWire::PartRange, 4>& ranges, std::size_t count) {
	std::array<uint8, RequestWire::AskHeader + 4 * 5> bytes = CrcAskBytes(session, RequestWire::KindAsk, flags, 0x2A, ranges, count);
	return layer.Take(Meta{}, std::span<const uint8>(bytes.data(), RequestWire::AskHeader + count * 5)).IsOk();
}


// Sends a START of a download to the receiver, with the CRC when hasCrc.
template<typename LayerT>
bool TakeDownloadStart(LayerT& layer, const CrcSession& session, uint32 size, bool hasCrc, uint32 crc) {
	RequestWire::StartFields start{};
	start.number = session.number;
	start.tag = session.tag;
	start.size = size;
	start.partBytes = 50;
	start.width = 3;
	start.dataTag = 0x2A;
	start.hasCrc = hasCrc;
	start.crc = crc;
	std::array<uint8, RequestWire::StartCrcSize> packet{};
	const std::size_t length = RequestWire::EncodeStart(start, std::span<uint8>(packet));
	return layer.Take(Meta{}, std::span<const uint8>(packet.data(), length)).IsOk();
}


// Sends the PART of a download at an index, with the 50 bytes of the data at that index (the last part may be shorter).
template<typename LayerT>
bool TakeDownloadPart(LayerT& layer, const CrcSession& session, uint32 index, uint32 size) {
	const uint32 offset = index * 50u;
	const uint32 bytes = std::min<uint32>(50u, size - offset);
	std::array<uint8, 64> data{};
	for (uint32 byte = 0; byte < bytes; byte++) {
		data[byte] = CrcDataByte(offset + byte);
	}

	RequestWire::PartFields part{};
	part.number = session.number;
	part.tag = session.tag;
	part.index = index;
	std::array<uint8, 64> packet{};
	const std::size_t length = RequestWire::EncodePart(part, std::span<const uint8>(data.data(), bytes), 3, std::span<uint8>(packet));
	return length > 0 && layer.Take(Meta{}, std::span<const uint8>(packet.data(), length)).IsOk();
}


// Sends the FINAL of a download with its status and CRC-32, as the sender writes it.
template<typename LayerT>
bool TakeDownloadFinal(LayerT& layer, const CrcSession& session, uint32 crc) {
	std::array<uint8, RequestWire::FinalHeader + 4> packet{};
	packet[0] = RequestWire::KindFinal;
	PutLe16(packet.data() + 1, session.number);
	packet[3] = session.tag;
	packet[4] = RequestWire::CodeOk;
	packet[5] = 0;
	PutLe32(packet.data() + 6, crc);
	return layer.Take(Meta{}, std::span<const uint8>(packet.data(), packet.size())).IsOk();
}


// Sends a PART of an upload at an index, from the requester.
template<typename LayerT>
bool TakeUploadPart(LayerT& layer, const CrcSession& session, uint32 index, uint32 size) {
	const uint32 offset = index * 50u;
	const uint32 bytes = std::min<uint32>(50u, size - offset);
	std::array<uint8, 64> data{};
	for (uint32 byte = 0; byte < bytes; byte++) {
		data[byte] = CrcDataByte(offset + byte);
	}

	RequestWire::PartFields part{};
	part.number = session.number;
	part.tag = session.tag;
	part.index = index;
	std::array<uint8, 64> packet{};
	const std::size_t length = RequestWire::EncodePartOfKind(RequestWire::KindUploadPart, part, std::span<const uint8>(data.data(), bytes), 3, std::span<uint8>(packet));
	return length > 0 && layer.Take(Meta{}, std::span<const uint8>(packet.data(), length)).IsOk();
}


// Sends the END of an upload with its code and the CRC-32 that the requester computed.
template<typename LayerT>
bool TakeEnd(LayerT& layer, const CrcSession& session, uint32 crc) {
	RequestWire::EndFields end{};
	end.number = session.number;
	end.tag = session.tag;
	end.code = RequestWire::CodeOk;
	end.hasCrc = true;
	end.crc = crc;
	std::array<uint8, RequestWire::EndCrcSize> packet{};
	const std::size_t length = RequestWire::EncodeEnd(end, std::span<uint8>(packet));
	return length > 0 && layer.Take(Meta{}, std::span<const uint8>(packet.data(), length)).IsOk();
}


// The device's download: the request is opened, the source is sent, the START and the parts are read from the layer's bulk packets, and the
// asks are given by the test. Returns the number of packets taken, so a test can check its size.
template<typename LayerT>
std::size_t DrainBulk(LayerT& layer, std::array<std::array<uint8, 64>, 16>& out, std::array<std::size_t, 16>& lengths) {
	std::size_t count = 0;
	for (std::size_t attempt = 0; attempt < 64 && count < out.size(); attempt++) {
		Meta meta{};
		Result<std::size_t> produced = layer.Next(meta, std::span<uint8>(out[count]));
		if (produced.IsOk()) {
			lengths[count] = produced.Value();
			count++;
		}
	}

	return count;
}


// The download's START is sent with the source's CRC when the source knows it: 19 bytes, else 15.
void TestDownloadFinalCarriesTheCrcInHex() {
	CrcWireLog log{};
	Outbox outbox(&log, &RecordCrcWire, nullptr, nullptr);
	CrcDevice device{};
	CrcSession session{0x0101, 0x09};
	SIM_EXPECT(OpenRead(device, session, outbox));
	CrcSource source(200, false);
	SIM_EXPECT(heldRead.Send(source, CrcStatus::done) == ResultStatus::ok);

	std::array<std::array<uint8, 64>, 16> bulk{};
	std::array<std::size_t, 16> lengths{};
	SIM_EXPECT(DrainBulk(device, bulk, lengths) == 1);
	SIM_EXPECT(lengths[0] == RequestWire::StartSize);
	SIM_EXPECT(bulk[0][0] == RequestWire::KindStart);
	SIM_EXPECT(GetLe16(bulk[0].data() + 1) == session.number);

	// The receiver asks for all four parts in order: the CRC is then the one of the data as the parts pass.
	std::array<RequestWire::PartRange, 4> ranges{};
	ranges[0] = {0, 4};
	SIM_EXPECT(TakeDownloadAsk(device, session, 0, ranges, 1));
	SIM_EXPECT(DrainBulk(device, bulk, lengths) == 4);
	SIM_EXPECT(lengths[0] == RequestWire::PartHeader + 3 + 50);
	SIM_EXPECT(TakeDownloadAsk(device, session, RequestWire::AskDoneFlag, ranges, 0));
	device.Process(1000u, outbox);

	std::span<const uint8> finalPacket = LastPacket(log);
	SIM_EXPECT(finalPacket.size() == RequestWire::FinalHeader + 4);
	SIM_EXPECT(finalPacket[0] == RequestWire::KindFinal && finalPacket[4] == RequestWire::CodeOk && finalPacket[5] == 0);
	SIM_EXPECT(GetLe32(finalPacket.data() + 6) == WholeCrc(200));
}


// Parts asked out of order: parts 2 and 3 come first and are read before the cursor reaches them, then parts 0 and 1. The rest of the CRC is
// read by the catch-up after the ask that says done, so the FINAL still carries the CRC of the whole data.
void TestOutOfOrderPartsCatchUpToTheWholeCrc() {
	CrcWireLog log{};
	Outbox outbox(&log, &RecordCrcWire, nullptr, nullptr);
	CrcDevice device{};
	CrcSession session{0x0102, 0x0A};
	SIM_EXPECT(OpenRead(device, session, outbox));
	CrcSource source(200, false);
	SIM_EXPECT(heldRead.Send(source, CrcStatus::done) == ResultStatus::ok);
	std::array<std::array<uint8, 64>, 16> bulk{};
	std::array<std::size_t, 16> lengths{};
	(void)DrainBulk(device, bulk, lengths);

	std::array<RequestWire::PartRange, 4> late{};
	late[0] = {2, 2};
	SIM_EXPECT(TakeDownloadAsk(device, session, 0, late, 1));
	SIM_EXPECT(DrainBulk(device, bulk, lengths) == 2);

	std::array<RequestWire::PartRange, 4> early{};
	early[0] = {0, 2};
	SIM_EXPECT(TakeDownloadAsk(device, session, 0, early, 1));
	SIM_EXPECT(DrainBulk(device, bulk, lengths) == 2);

	SIM_EXPECT(TakeDownloadAsk(device, session, RequestWire::AskDoneFlag, early, 0));
	for (std::size_t step = 0; step < 8 && LastPacket(log).size() != RequestWire::FinalHeader + 4; step++) {
		device.Process(1000u + static_cast<uint32>(step), outbox);
	}

	std::span<const uint8> finalPacket = LastPacket(log);
	SIM_EXPECT(finalPacket.size() == RequestWire::FinalHeader + 4);
	SIM_EXPECT(GetLe32(finalPacket.data() + 6) == WholeCrc(200));
}


// A busy source during the catch-up waits: every third read is busy, and the FINAL still comes with the whole CRC.
void TestBusySourceDuringCatchUpKeepsTheCrc() {
	CrcWireLog log{};
	Outbox outbox(&log, &RecordCrcWire, nullptr, nullptr);
	CrcDevice device{};
	CrcSession session{0x0103, 0x0B};
	SIM_EXPECT(OpenRead(device, session, outbox));
	CrcSource source(200, false);
	source.busyEvery = 3;
	SIM_EXPECT(heldRead.Send(source, CrcStatus::done) == ResultStatus::ok);
	std::array<std::array<uint8, 64>, 16> bulk{};
	std::array<std::size_t, 16> lengths{};
	(void)DrainBulk(device, bulk, lengths);

	std::array<RequestWire::PartRange, 4> late{};
	late[0] = {2, 2};
	SIM_EXPECT(TakeDownloadAsk(device, session, 0, late, 1));
	(void)DrainBulk(device, bulk, lengths);
	std::array<RequestWire::PartRange, 4> early{};
	early[0] = {0, 2};
	SIM_EXPECT(TakeDownloadAsk(device, session, 0, early, 1));
	(void)DrainBulk(device, bulk, lengths);

	SIM_EXPECT(TakeDownloadAsk(device, session, RequestWire::AskDoneFlag, early, 0));
	for (std::size_t step = 0; step < 64 && LastPacket(log).size() != RequestWire::FinalHeader + 4; step++) {
		device.Process(1000u + static_cast<uint32>(step), outbox);
	}

	std::span<const uint8> finalPacket = LastPacket(log);
	SIM_EXPECT(finalPacket.size() == RequestWire::FinalHeader + 4);
	SIM_EXPECT(GetLe32(finalPacket.data() + 6) == WholeCrc(200));
}


// A source that knows its CRC sends it in the START and in the FINAL, and reads no byte beyond its parts: four reads for four parts.
void TestSourceCrcIsSentAndNoBytesAreRead() {
	CrcWireLog log{};
	Outbox outbox(&log, &RecordCrcWire, nullptr, nullptr);
	CrcDevice device{};
	CrcSession session{0x0104, 0x0C};
	SIM_EXPECT(OpenRead(device, session, outbox));
	CrcSource source(200, true);
	SIM_EXPECT(heldRead.Send(source, CrcStatus::done) == ResultStatus::ok);
	std::array<std::array<uint8, 64>, 16> bulk{};
	std::array<std::size_t, 16> lengths{};
	(void)DrainBulk(device, bulk, lengths);
	SIM_EXPECT(lengths[0] == RequestWire::StartCrcSize);
	RequestWire::StartFields start{};
	SIM_EXPECT(RequestWire::DecodeStart(std::span<const uint8>(bulk[0].data(), lengths[0]), start));
	SIM_EXPECT(start.hasCrc && start.crc == WholeCrc(200));

	std::array<RequestWire::PartRange, 4> ranges{};
	ranges[0] = {0, 4};
	SIM_EXPECT(TakeDownloadAsk(device, session, 0, ranges, 1));
	(void)DrainBulk(device, bulk, lengths);
	SIM_EXPECT(TakeDownloadAsk(device, session, RequestWire::AskDoneFlag, ranges, 0));
	device.Process(1000u, outbox);

	std::span<const uint8> finalPacket = LastPacket(log);
	SIM_EXPECT(finalPacket.size() == RequestWire::FinalHeader + 4);
	SIM_EXPECT(GetLe32(finalPacket.data() + 6) == WholeCrc(200));
	SIM_EXPECT(source.reads == 4);
}


// A download whose parts come in order: the receiver with ReadBack checks the CRC it computed against the FINAL's, and ends ok.
void TestReadBackMatchEndsOk() {
	CrcWireLog log{};
	Outbox outbox(&log, &RecordCrcWire, nullptr, nullptr);
	CrcReceiver receiver{};
	CrcReceiver::Handle handle(receiver, outbox);
	handle.SetSession(1);
	CrcSink sink{};
	CrcSession session{0x0105, 0x0D};
	finalCalls = 0;
	finalResult = ResultStatus::notAvailable;
	SIM_EXPECT(SendRead(handle, sink).IsOk());
	session.number = static_cast<uint16>(GetLe16(LastPacket(log).data() + 2));
	session.tag = LastPacket(log)[4];
	SIM_EXPECT(TakeDownloadStart(receiver, session, 200, false, 0));
	for (uint32 index = 0; index < 4; index++) {
		SIM_EXPECT(TakeDownloadPart(receiver, session, index, 200));
	}

	ProcessUntilDone(receiver, outbox, log);
	SIM_EXPECT(LastPacket(log)[0] == RequestWire::KindAsk);
	SIM_EXPECT(LastPacket(log)[4] == RequestWire::AskDoneFlag);
	SIM_EXPECT(TakeDownloadFinal(receiver, session, WholeCrc(200)));
	SIM_EXPECT(finalCalls == 1 && finalResult == ResultStatus::ok);
	SIM_EXPECT(sink.finishes == 1 && sink.finalSinkResult == ResultStatus::ok);
	SIM_EXPECT(sink.readBacksAt[0] == 0);
}


// A part that comes above a hole is written, and it is read back once, when the hole fills: the parts 1, 2 and 3 are read back, and part 0 is
// added from its packet.
void TestPartAboveHoleIsReadBackOnce() {
	CrcWireLog log{};
	Outbox outbox(&log, &RecordCrcWire, nullptr, nullptr);
	CrcReceiver receiver{};
	CrcReceiver::Handle handle(receiver, outbox);
	handle.SetSession(1);
	CrcSink sink{};
	CrcSession session{0x0106, 0x0E};
	finalCalls = 0;
	SIM_EXPECT(SendRead(handle, sink).IsOk());
	session.number = static_cast<uint16>(GetLe16(LastPacket(log).data() + 2));
	session.tag = LastPacket(log)[4];
	SIM_EXPECT(TakeDownloadStart(receiver, session, 200, false, 0));
	for (uint32 index = 1; index < 4; index++) {
		SIM_EXPECT(TakeDownloadPart(receiver, session, index, 200));
	}

	SIM_EXPECT(TakeDownloadPart(receiver, session, 0, 200));
	ProcessUntilDone(receiver, outbox, log);
	SIM_EXPECT(LastPacket(log)[4] == RequestWire::AskDoneFlag);
	SIM_EXPECT(TakeDownloadFinal(receiver, session, WholeCrc(200)));
	SIM_EXPECT(finalCalls == 1 && finalResult == ResultStatus::ok);
	SIM_EXPECT(sink.readBacksAt[0] == 0);
	SIM_EXPECT(sink.readBacksAt[50] == 1);
	SIM_EXPECT(sink.readBacksAt[100] == 1);
	SIM_EXPECT(sink.readBacksAt[150] == 1);
}


// A corrupted byte in the sink, above a hole, gives invalidData: the handler and the sink both see it.
void TestCorruptedSinkByteIsInvalidData() {
	CrcWireLog log{};
	Outbox outbox(&log, &RecordCrcWire, nullptr, nullptr);
	CrcReceiver receiver{};
	CrcReceiver::Handle handle(receiver, outbox);
	handle.SetSession(1);
	CrcSink sink{};
	sink.corruptOffset = 100;
	CrcSession session{0x0107, 0x0F};
	finalCalls = 0;
	finalResult = ResultStatus::notAvailable;
	SIM_EXPECT(SendRead(handle, sink).IsOk());
	session.number = static_cast<uint16>(GetLe16(LastPacket(log).data() + 2));
	session.tag = LastPacket(log)[4];
	SIM_EXPECT(TakeDownloadStart(receiver, session, 200, false, 0));
	for (uint32 index = 1; index < 4; index++) {
		SIM_EXPECT(TakeDownloadPart(receiver, session, index, 200));
	}

	SIM_EXPECT(TakeDownloadPart(receiver, session, 0, 200));
	receiver.Process(1000u, outbox);
	SIM_EXPECT(TakeDownloadFinal(receiver, session, WholeCrc(200)));
	SIM_EXPECT(finalCalls == 1 && finalResult == ResultStatus::invalidData);
	SIM_EXPECT(sink.finishes == 1 && sink.finalSinkResult == ResultStatus::invalidData);
}


// A receiver whose sink has no ReadBack gets the sender's CRC in its Finish, and no read-back is made.
void TestReceiverWithoutReadBackGetsTheCrcInFinish() {
	CrcWireLog log{};
	Outbox outbox(&log, &RecordCrcWire, nullptr, nullptr);
	CrcReceiver receiver{};
	CrcReceiver::Handle handle(receiver, outbox);
	handle.SetSession(1);
	CrcSink sink{};
	sink.readBackSupported = false;
	CrcSession session{0x0108, 0x10};
	finalCalls = 0;
	SIM_EXPECT(SendRead(handle, sink).IsOk());
	session.number = static_cast<uint16>(GetLe16(LastPacket(log).data() + 2));
	session.tag = LastPacket(log)[4];
	SIM_EXPECT(TakeDownloadStart(receiver, session, 200, false, 0));
	for (uint32 index = 0; index < 4; index++) {
		SIM_EXPECT(TakeDownloadPart(receiver, session, index, 200));
	}

	receiver.Process(1000u, outbox);
	SIM_EXPECT(TakeDownloadFinal(receiver, session, WholeCrc(200)));
	SIM_EXPECT(finalCalls == 1 && finalResult == ResultStatus::ok);
	SIM_EXPECT(sink.finishes == 1 && sink.finalSinkResult == ResultStatus::ok);
	SIM_EXPECT(sink.finalSinkCrc.IsOk() && sink.finalSinkCrc.Value() == WholeCrc(200));
}


// A START that carries a CRC and a FINAL with another one: the transfer ends with invalidData, and the sink sees it.
void TestStartCrcMustMatchTheFinalCrc() {
	CrcWireLog log{};
	Outbox outbox(&log, &RecordCrcWire, nullptr, nullptr);
	CrcReceiver receiver{};
	CrcReceiver::Handle handle(receiver, outbox);
	handle.SetSession(1);
	CrcSink sink{};
	sink.readBackSupported = false;
	CrcSession session{0x0109, 0x11};
	finalCalls = 0;
	finalResult = ResultStatus::notAvailable;
	SIM_EXPECT(SendRead(handle, sink).IsOk());
	session.number = static_cast<uint16>(GetLe16(LastPacket(log).data() + 2));
	session.tag = LastPacket(log)[4];
	SIM_EXPECT(TakeDownloadStart(receiver, session, 200, true, WholeCrc(200)));
	for (uint32 index = 0; index < 4; index++) {
		SIM_EXPECT(TakeDownloadPart(receiver, session, index, 200));
	}

	receiver.Process(1000u, outbox);
	SIM_EXPECT(TakeDownloadFinal(receiver, session, WholeCrc(200) ^ 1u));
	SIM_EXPECT(finalCalls == 1 && finalResult == ResultStatus::invalidData);
	SIM_EXPECT(sink.finishes == 1 && sink.finalSinkResult == ResultStatus::invalidData);
}


// The END of an upload carries the requester's CRC-32 in hex, and the upload receiver with ReadBack ends ok when it matches.
void TestUploadEndCarriesTheCrcInHexAndMatchEndsOk() {
	CrcWireLog log{};
	Outbox outbox(&log, &RecordCrcWire, nullptr, nullptr);
	CrcUploadReceiver responder{};
	CrcSession session{0x010A, 0x12};
	CrcSink sink{};
	finalCalls = 0;
	finalResult = ResultStatus::notAvailable;
	uploadSink = &sink;
	SIM_EXPECT(OpenWrite(responder, outbox, session, 200, 0x2A, false, 0));
	SIM_EXPECT(uploadReceive == ResultStatus::ok);
	SIM_EXPECT(TakeUploadPart(responder, session, 0, 200));
	SIM_EXPECT(TakeUploadPart(responder, session, 1, 200));
	SIM_EXPECT(TakeUploadPart(responder, session, 2, 200));
	SIM_EXPECT(TakeUploadPart(responder, session, 3, 200));
	responder.Process(1000u, outbox);
	SIM_EXPECT(LastPacket(log)[0] == RequestWire::KindUploadAsk && LastPacket(log)[4] == RequestWire::AskDoneFlag);
	SIM_EXPECT(TakeEnd(responder, session, WholeCrc(200)));
	responder.Process(1001u, outbox);
	SIM_EXPECT(sink.finishes == 1 && sink.finalSinkResult == ResultStatus::ok);
	SIM_EXPECT(sink.finalSinkCrc.IsOk() && sink.finalSinkCrc.Value() == WholeCrc(200));
	std::span<const uint8> finalPacket = LastPacket(log);
	SIM_EXPECT(finalPacket.size() == RequestWire::FinalHeader && finalPacket[0] == RequestWire::KindFinal && finalPacket[4] == RequestWire::CodeOk);
}


// An END whose CRC is not the upload's: the responder ends the ticket with an error final of invalidData, and its sink gets invalidData.
void TestUploadEndWithAWrongCrcIsInvalidData() {
	CrcWireLog log{};
	Outbox outbox(&log, &RecordCrcWire, nullptr, nullptr);
	CrcUploadReceiver responder{};
	CrcSession session{0x010B, 0x13};
	CrcSink sink{};
	uploadSink = &sink;
	SIM_EXPECT(OpenWrite(responder, outbox, session, 200, 0x2A, false, 0));
	SIM_EXPECT(uploadReceive == ResultStatus::ok);
	for (uint32 index = 0; index < 4; index++) {
		SIM_EXPECT(TakeUploadPart(responder, session, index, 200));
	}

	responder.Process(1000u, outbox);
	SIM_EXPECT(TakeEnd(responder, session, WholeCrc(200) ^ 0x80000000u));
	responder.Process(1001u, outbox);
	std::span<const uint8> finalPacket = LastPacket(log);
	SIM_EXPECT(finalPacket.size() == RequestWire::FinalErrorSize);
	SIM_EXPECT(finalPacket[0] == RequestWire::KindFinal && finalPacket[4] == RequestWire::CodeInvalidData);
	SIM_EXPECT(sink.finishes == 1 && sink.finalSinkResult == ResultStatus::invalidData);
}


// Runs the responder's Process until its upload ASK with the done flag has gone out. The read-back of the parts above a hole takes a Process
// per chunk, so one Process is not always enough.
template<typename LayerT, typename OutboxT>
void ProcessUntilUploadDone(LayerT& layer, const OutboxT& outbox, const CrcWireLog& log) {
	for (uint32 step = 0; step < 16; step++) {
		layer.Process(1000u + step, outbox);
		std::span<const uint8> last = LastPacket(log);
		if (last.size() >= RequestWire::AskHeader && last[0] == RequestWire::KindUploadAsk && (last[4] & RequestWire::AskDoneFlag) != 0) {
			return;
		}
	}
}


// An upload whose sink corrupts a byte of a part that the responder reads back. Parts 1 to 3 come above a hole, so their CRC is read back
// from the sink when the cursor reaches them. The byte at offset 100 is flipped on that read-back, so the running CRC is not the END's: the
// responder ends the ticket with an error final of invalidData, and its sink gets invalidData. The read-back of the corrupted part is counted.
void TestUploadReadBackCorruptionIsInvalidData() {
	CrcWireLog log{};
	Outbox outbox(&log, &RecordCrcWire, nullptr, nullptr);
	CrcUploadReceiver responder{};
	CrcSession session{0x010C, 0x14};
	CrcSink sink{};
	sink.corruptOffset = 100;
	uploadSink = &sink;
	finalCalls = 0;
	finalResult = ResultStatus::notAvailable;
	SIM_EXPECT(OpenWrite(responder, outbox, session, 200, 0x2A, false, 0));
	SIM_EXPECT(uploadReceive == ResultStatus::ok);
	for (uint32 index = 1; index < 4; index++) {
		SIM_EXPECT(TakeUploadPart(responder, session, index, 200));
	}

	SIM_EXPECT(TakeUploadPart(responder, session, 0, 200));
	ProcessUntilUploadDone(responder, outbox, log);
	SIM_EXPECT(LastPacket(log)[0] == RequestWire::KindUploadAsk && LastPacket(log)[4] == RequestWire::AskDoneFlag);
	SIM_EXPECT(sink.readBacksAt[100] == 1);
	SIM_EXPECT(TakeEnd(responder, session, WholeCrc(200)));
	responder.Process(1001u, outbox);
	std::span<const uint8> finalPacket = LastPacket(log);
	SIM_EXPECT(finalPacket.size() == RequestWire::FinalErrorSize);
	SIM_EXPECT(finalPacket[0] == RequestWire::KindFinal && finalPacket[4] == RequestWire::CodeInvalidData);
	SIM_EXPECT(sink.finishes == 1 && sink.finalSinkResult == ResultStatus::invalidData);
}


// The ping and the health of the chain of the download with TransferCrc: the receiver has the two built-in slots, the transfer and the CRC.
using PingCrcReceiver = VUB::RequestsOf<CrcCommands, VUB::Handlers<>, RequestsOptions{.open = 2, .ping = true, .pingPadding = 16, .health = true,
	.transfers = 1, .partBytes = 50, .askRanges = 4, .transferWindow = 16, .transferCrc = true}>;


inline ResultStatus crcPingResult = ResultStatus::invalidData;
inline ResultStatus crcHealthResult = ResultStatus::invalidData;


void OnCrcPing(ResultStatus result, uint32 roundTripUs) {
	(void)roundTripUs;
	crcPingResult = result;
}


void OnCrcHealth(const VUB::HealthReport<VUB::NoBody>& report) {
	crcHealthResult = report.result;
}


// The identity of the request the layer last sent: its number and its tag.
CrcSession RequestSessionOf(const CrcWireLog& log) {
	return CrcSession{static_cast<uint16>(GetLe16(LastPacket(log).data() + 2)), LastPacket(log)[4]};
}


// The largest FINAL of a built-in request: a health FINAL, with 28 counter bytes after its header. A ping FINAL is its first 10 bytes, the header
// and the stamp.
constexpr std::size_t builtInFinalBytes = 34;


// Sends the FINAL of a ping or a health request of the session, with code ok and status 0. The bytes after the status are zero.
template<typename LayerT>
bool TakeBuiltInFinal(LayerT& layer, const CrcSession& session, std::size_t size) {
	std::array<uint8, builtInFinalBytes> packet{};
	packet[0] = RequestWire::KindFinal;
	PutLe16(packet.data() + 1, session.number);
	packet[3] = session.tag;
	packet[4] = RequestWire::CodeOk;
	packet[5] = 0;
	return layer.Take(Meta{}, std::span<const uint8>(packet.data(), size)).IsOk();
}


// A download on the chain after a built-in request has been answered: it is sent, its START and its parts are taken, and its FINAL carries the
// CRC of the data. The download ends ok, and so does its sink.
void RunDownloadAfterBuiltIn(PingCrcReceiver& receiver, PingCrcReceiver::Handle& handle, const Outbox& outbox, CrcWireLog& log, CrcSink& sink) {
	finalCalls = 0;
	finalResult = ResultStatus::notAvailable;
	Result<RequestId> sent = handle.Send<CrcCommand::read, &OnCrcFinal>(CrcRead{0}, sink);
	SIM_EXPECT(sent.IsOk());
	const CrcSession session = RequestSessionOf(log);
	SIM_EXPECT(TakeDownloadStart(receiver, session, 200, false, 0));
	for (uint32 index = 0; index < 4; index++) {
		SIM_EXPECT(TakeDownloadPart(receiver, session, index, 200));
	}

	ProcessUntilDone(receiver, outbox, log);
	SIM_EXPECT(LastPacket(log)[0] == RequestWire::KindAsk);
	SIM_EXPECT(LastPacket(log)[4] == RequestWire::AskDoneFlag);
	SIM_EXPECT(TakeDownloadFinal(receiver, session, WholeCrc(200)));
	SIM_EXPECT(finalCalls == 1 && finalResult == ResultStatus::ok);
	SIM_EXPECT(sink.finishes == 1 && sink.finalSinkResult == ResultStatus::ok);
}


// A ping on the chain with TransferCrc: its FINAL is ok and its handler gets ok. A download with the CRC then runs on the same chain and ends ok.
// The ping's slot is a built-in one, so its FINAL takes no CRC check.
void TestPingThenCrcDownloadEndsOk() {
	CrcWireLog log{};
	Outbox outbox(&log, &RecordCrcWire, nullptr, nullptr);
	PingCrcReceiver receiver{};
	PingCrcReceiver::Handle handle(receiver, outbox);
	handle.SetSession(1);
	CrcSink sink{};
	crcPingResult = ResultStatus::invalidData;
	SIM_EXPECT(handle.Ping<&OnCrcPing>(0) == ResultStatus::ok);
	receiver.Process(0u, outbox);
	SIM_EXPECT(LastPacket(log)[0] == RequestWire::KindRequest);
	SIM_EXPECT(TakeBuiltInFinal(receiver, RequestSessionOf(log), 10));
	receiver.Process(500u, outbox);
	SIM_EXPECT(crcPingResult == ResultStatus::ok);
	RunDownloadAfterBuiltIn(receiver, handle, outbox, log, sink);
}


// A health request on the chain with TransferCrc: its FINAL is ok and its handler gets ok. A download with the CRC then runs on the same chain
// and ends ok. The health's slot is a built-in one, so its FINAL takes no CRC check.
void TestHealthThenCrcDownloadEndsOk() {
	CrcWireLog log{};
	Outbox outbox(&log, &RecordCrcWire, nullptr, nullptr);
	PingCrcReceiver receiver{};
	PingCrcReceiver::Handle handle(receiver, outbox);
	handle.SetSession(1);
	CrcSink sink{};
	crcHealthResult = ResultStatus::invalidData;
	SIM_EXPECT(handle.Health<&OnCrcHealth>() == ResultStatus::ok);
	receiver.Process(0u, outbox);
	SIM_EXPECT(LastPacket(log)[0] == RequestWire::KindRequest);
	SIM_EXPECT(TakeBuiltInFinal(receiver, RequestSessionOf(log), builtInFinalBytes));
	receiver.Process(500u, outbox);
	SIM_EXPECT(crcHealthResult == ResultStatus::ok);
	RunDownloadAfterBuiltIn(receiver, handle, outbox, log, sink);
}


int main() {
	TestDownloadFinalCarriesTheCrcInHex();
	TestOutOfOrderPartsCatchUpToTheWholeCrc();
	TestBusySourceDuringCatchUpKeepsTheCrc();
	TestSourceCrcIsSentAndNoBytesAreRead();
	TestReadBackMatchEndsOk();
	TestPartAboveHoleIsReadBackOnce();
	TestCorruptedSinkByteIsInvalidData();
	TestReceiverWithoutReadBackGetsTheCrcInFinish();
	TestStartCrcMustMatchTheFinalCrc();
	TestUploadEndCarriesTheCrcInHexAndMatchEndsOk();
	TestUploadEndWithAWrongCrcIsInvalidData();
	TestUploadReadBackCorruptionIsInvalidData();
	TestPingThenCrcDownloadEndsOk();
	TestHealthThenCrcDownloadEndsOk();
	return SimFinish("TestVubTransferCrc");
}
