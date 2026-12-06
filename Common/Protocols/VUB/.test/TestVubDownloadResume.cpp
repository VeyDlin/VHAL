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

// The data change of a download, and the resume of one after a restart: Final::DataChanged, and Send with ResumeAt. The test plays the sender
// through the wire's encoders and reads the packets the layer sends. Times are in microseconds; the reply timeout of the command is one second.


enum class ResumeCommand : uint8 {
	read = 0x61
};


enum class ResumeStatus : uint8 {
	done = 0
};


struct ResumeRead {
	uint8 which = 0;
};


namespace VUB {

template<>
struct BodyOf<ResumeRead> {
	static consteval auto Layout() {
		return Fields<ResumeRead>()
			.Field<&ResumeRead::which>();
	}
};

}


using ResumeCommands = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<ResumeCommand::read>()
			.Request<ResumeRead>()
			.Reply<ResumeStatus>()
			.Download()
			.TicketTimeoutMs(10000)
			.ReplyTimeoutMs(1000);
}>;


inline std::size_t finalCalls = 0;
inline ResultStatus finalResult = ResultStatus::notAvailable;
inline bool finalDataChanged = false;


void OnResumeFinal(const VUB::Final<ResumeStatus, VUB::NoBody>& reply) {
	finalCalls++;
	finalResult = reply.result;
	finalDataChanged = reply.DataChanged();
}


// The receiver of the tests: one requester with two open requests and one transfer, parts of 50 bytes, a window of 16 parts, and three stalled asks.
using ResumeReceiver = VUB::RequestsOf<ResumeCommands, VUB::Handlers<>, RequestsOptions{.open = 2, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferWindow = 16, .stallAsks = 3}>;


// The packets the layer sent: up to 256 of them, each kept up to 64 bytes.
struct ResumeLog {
	std::array<std::array<uint8, 64>, 256> packets{};
	std::array<std::size_t, 256> lengths{};
	std::size_t count = 0;
};


ResultStatus RecordResume(void* owner, std::span<const uint8> packet, const Meta&) {
	ResumeLog* log = static_cast<ResumeLog*>(owner);
	if (log->count < log->packets.size()) {
		const std::size_t length = std::min<std::size_t>(packet.size(), 64);
		for (std::size_t index = 0; index < length; index++) {
			log->packets[log->count][index] = packet[index];
		}

		log->lengths[log->count] = packet.size();
	}

	log->count++;
	return ResultStatus::ok;
}


// The number of packets of a kind the log holds.
std::size_t CountResumeKind(const ResumeLog& log, uint8 kind) {
	std::size_t found = 0;
	for (std::size_t index = 0; index < log.count && index < log.packets.size(); index++) {
		if (log.packets[index][0] == kind) {
			found++;
		}
	}

	return found;
}


// The last packet of a kind the log holds, or the count of the log when there is none.
std::size_t LastResumeOfKind(const ResumeLog& log, uint8 kind) {
	std::size_t last = log.count;
	for (std::size_t index = 0; index < log.count && index < log.packets.size(); index++) {
		if (log.packets[index][0] == kind) {
			last = index;
		}
	}

	return last;
}


// The byte of the sender's data at an offset.
uint8 ResumeByte(uint32 offset) {
	return static_cast<uint8>((offset * 131u + 9u) & 0xFFu);
}


// A sink that keeps the data at its offsets, counts the writes of each offset, and records its Finish.
class ResumeSink : public VUB::ISink {
public:
	std::array<uint8, 1024> data{};
	std::array<uint8, 1024> writesAt{};
	std::size_t finishes = 0;
	ResultStatus finishResult = ResultStatus::notAvailable;


	ResultStatus Write(uint32 offset, std::span<const uint8> bytes) override {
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
		finishResult = result;
	}
};


struct ResumeSession {
	uint8 number0 = 0;
	uint8 number1 = 0;
	uint8 tag = 0;
	uint16 number = 0;
};


// The number and tag of the request, read from the REQUEST packet, which is the last packet the log holds after the Send.
ResumeSession ResumeIdentity(const ResumeLog& log) {
	ResumeSession session{};
	if (log.count == 0) {
		return session;
	}

	const std::size_t last = log.count - 1;
	session.number0 = log.packets[last][2];
	session.number1 = log.packets[last][3];
	session.tag = log.packets[last][4];
	session.number = static_cast<uint16>(session.number0 | (session.number1 << 8));
	return session;
}


// Starts a download with the sink, and the resume if it is given: the request goes out, and its number and tag are read from the log.
Result<RequestId> SendResumable(ResumeReceiver::Handle& handle, ISink& sink, const ResumeAt* resume) {
	if (resume == nullptr) {
		return handle.template Send<ResumeCommand::read, &OnResumeFinal>(ResumeRead{0}, sink);
	}

	return handle.template Send<ResumeCommand::read, &OnResumeFinal>(ResumeRead{0}, sink, *resume);
}


// Takes the START of the transfer, with the size, the part size of 50 bytes, width 1 and the data tag.
bool TakeResumeStart(ResumeReceiver& layer, const ResumeSession& session, uint32 size, uint32 dataTag) {
	RequestWire::StartFields start{};
	start.number = session.number;
	start.tag = session.tag;
	start.size = size;
	start.partBytes = 50;
	start.width = 1;
	start.dataTag = dataTag;
	std::array<uint8, RequestWire::StartSize> packet{};
	const std::size_t length = RequestWire::EncodeStart(start, std::span<uint8>(packet));
	return layer.Take(Meta{}, std::span<const uint8>(packet.data(), length)).IsOk();
}


// Takes a PART of the data at an index, with the bytes of a 50-byte part (the last part may be shorter), width 1.
bool TakeResumePart(ResumeReceiver& layer, const ResumeSession& session, uint32 index, uint32 size) {
	const uint32 offset = index * 50u;
	const uint32 bytes = std::min<uint32>(50u, size - offset);
	std::array<uint8, 64> data{};
	for (uint32 byte = 0; byte < bytes; byte++) {
		data[byte] = ResumeByte(offset + byte);
	}

	RequestWire::PartFields part{};
	part.number = session.number;
	part.tag = session.tag;
	part.index = index;
	std::array<uint8, 64> packet{};
	const std::size_t length = RequestWire::EncodePart(part, std::span<const uint8>(data.data(), bytes), 1, std::span<uint8>(packet));
	return length > 0 && layer.Take(Meta{}, std::span<const uint8>(packet.data(), length)).IsOk();
}


// Takes the FINAL of the request with a code. The status is the reply's status, and it is read only for code 0.
bool TakeResumeFinal(ResumeReceiver& layer, const ResumeSession& session, uint8 code, uint8 status) {
	std::array<uint8, RequestWire::FinalHeader> packet{};
	packet[0] = RequestWire::KindFinal;
	packet[1] = session.number0;
	packet[2] = session.number1;
	packet[3] = session.tag;
	packet[4] = code;
	packet[5] = status;
	return layer.Take(Meta{}, std::span<const uint8>(packet.data(), packet.size())).IsOk();
}


// The ranges of an ASK of width 1: count at byte 9, then each range as first (1 byte) and length (2 bytes). Returns the number of parts the
// ranges name, in order, into indexes; the ranges are read from the packet at the position of the ASK in the log.
std::size_t AskPartsOf(const ResumeLog& log, std::size_t position, std::array<uint32, 64>& indexes) {
	const std::array<uint8, 64>& packet = log.packets[position];
	const uint8 count = packet[9];
	std::size_t total = 0;
	for (uint8 range = 0; range < count; range++) {
		const uint32 first = packet[10 + 3 * range];
		const uint32 length = static_cast<uint32>(packet[11 + 3 * range]) | (static_cast<uint32>(packet[12 + 3 * range]) << 8);
		for (uint32 index = first; index < first + length && total < indexes.size(); index++) {
			indexes[total] = index;
			total++;
		}
	}

	return total;
}


// The data of a transfer of 1000 bytes, resumed at byte 100 with the same size and tag: the parts below base are not asked, the first ASK
// carries the resume flag, and the transfer completes with every byte from base on, and no byte below base is written.
void TestResumeAtSameSizeAndTagCompletes() {
	finalCalls = 0;
	finalResult = ResultStatus::notAvailable;
	finalDataChanged = false;
	ResumeLog log{};
	Outbox outbox(&log, &RecordResume, nullptr, nullptr);
	ResumeReceiver layer{};
	ResumeReceiver::Handle handle(layer, outbox);
	handle.SetSession(31);
	ResumeSink sink{};
	const ResumeAt resume{1000, 0x5A, 100};
	SIM_EXPECT(SendResumable(handle, sink, &resume).IsOk());
	const ResumeSession session = ResumeIdentity(log);
	SIM_EXPECT(TakeResumeStart(layer, session, 1000, 0x5A));

	const uint32 parts = 20;
	std::size_t seen = 0;
	uint32 now = 1000;
	bool firstAsk = true;
	bool doneAsked = false;
	std::array<uint32, 64> indexes{};
	for (std::size_t round = 0; round < 200 && !doneAsked; round++) {
		layer.Process(now, outbox);
		now += 1000u;
		while (seen < log.count) {
			if (log.packets[seen][0] == RequestWire::KindAsk) {
				if (firstAsk) {
					SIM_EXPECT((log.packets[seen][4] & RequestWire::AskResumeFlag) != 0);
					SIM_EXPECT(log.packets[seen][10] == 2);
					firstAsk = false;
				}

				const std::size_t total = AskPartsOf(log, seen, indexes);
				for (std::size_t index = 0; index < total; index++) {
					SIM_EXPECT(indexes[index] >= 2);
					SIM_EXPECT(TakeResumePart(layer, session, indexes[index], 1000));
				}

				doneAsked = (log.packets[seen][4] & RequestWire::AskDoneFlag) != 0;
			}

			seen++;
		}
	}

	SIM_EXPECT(doneAsked);
	SIM_EXPECT(TakeResumeFinal(layer, session, RequestWire::CodeOk, static_cast<uint8>(ResumeStatus::done)));
	SIM_EXPECT(finalCalls == 1 && finalResult == ResultStatus::ok && !finalDataChanged);
	SIM_EXPECT(sink.finishes == 1 && sink.finishResult == ResultStatus::ok);
	SIM_EXPECT(sink.writesAt[0] == 0 && sink.writesAt[50] == 0);
	for (uint32 index = 2; index < parts; index++) {
		SIM_EXPECT(sink.writesAt[index * 50] == 1);
	}

	for (uint32 offset = 100; offset < 1000; offset++) {
		SIM_EXPECT(sink.data[offset] == ResumeByte(offset));
	}
}


// The base is in bytes and need not be a part multiple: 120 starts at part 2, the part that holds byte 120, rounded down to 100.
void TestResumeAtRoundsBaseDown() {
	ResumeLog log{};
	Outbox outbox(&log, &RecordResume, nullptr, nullptr);
	ResumeReceiver layer{};
	ResumeReceiver::Handle handle(layer, outbox);
	handle.SetSession(32);
	ResumeSink sink{};
	const ResumeAt resume{1000, 0x5A, 120};
	SIM_EXPECT(SendResumable(handle, sink, &resume).IsOk());
	const ResumeSession session = ResumeIdentity(log);
	SIM_EXPECT(TakeResumeStart(layer, session, 1000, 0x5A));
	layer.Process(1000, outbox);

	const std::size_t ask = LastResumeOfKind(log, RequestWire::KindAsk);
	SIM_EXPECT(ask < log.count);
	SIM_EXPECT(log.packets[ask][10] == 2);
	SIM_EXPECT(log.packets[ask][9] == 1);
}


// A START with another data tag ends the transfer at once: the requester sends a CANCEL, its sink gets invalidData, and its final handler
// gets invalidData with DataChanged. No ASK goes out.
void TestResumeAtOtherTagEndsWithDataChanged() {
	finalCalls = 0;
	finalResult = ResultStatus::notAvailable;
	finalDataChanged = false;
	ResumeLog log{};
	Outbox outbox(&log, &RecordResume, nullptr, nullptr);
	ResumeReceiver layer{};
	ResumeReceiver::Handle handle(layer, outbox);
	handle.SetSession(33);
	ResumeSink sink{};
	const ResumeAt resume{1000, 0x5A, 100};
	SIM_EXPECT(SendResumable(handle, sink, &resume).IsOk());
	const ResumeSession session = ResumeIdentity(log);
	SIM_EXPECT(TakeResumeStart(layer, session, 1000, 0x5B));
	SIM_EXPECT(sink.finishes == 1 && sink.finishResult == ResultStatus::invalidData);

	layer.Process(1000, outbox);
	layer.Process(2000, outbox);
	const std::array<uint8, RequestWire::CancelSize> cancel{RequestWire::KindCancel, session.number0, session.number1, session.tag};
	SIM_EXPECT(LastResumeOfKind(log, RequestWire::KindCancel) + 1 == log.count);
	SIM_EXPECT(std::equal(cancel.begin(), cancel.end(), log.packets[LastResumeOfKind(log, RequestWire::KindCancel)].begin()));
	SIM_EXPECT(CountResumeKind(log, RequestWire::KindAsk) == 0);
	SIM_EXPECT(finalCalls == 1 && finalResult == ResultStatus::invalidData && finalDataChanged);
	SIM_EXPECT(sink.finishes == 1);
}


// A START with another size ends the transfer the same way, although its data tag is the resumed one.
void TestResumeAtOtherSizeEndsWithDataChanged() {
	finalCalls = 0;
	finalResult = ResultStatus::notAvailable;
	finalDataChanged = false;
	ResumeLog log{};
	Outbox outbox(&log, &RecordResume, nullptr, nullptr);
	ResumeReceiver layer{};
	ResumeReceiver::Handle handle(layer, outbox);
	handle.SetSession(34);
	ResumeSink sink{};
	const ResumeAt resume{1000, 0x5A, 100};
	SIM_EXPECT(SendResumable(handle, sink, &resume).IsOk());
	const ResumeSession session = ResumeIdentity(log);
	SIM_EXPECT(TakeResumeStart(layer, session, 999, 0x5A));
	SIM_EXPECT(sink.finishes == 1 && sink.finishResult == ResultStatus::invalidData);

	layer.Process(1000, outbox);
	layer.Process(2000, outbox);
	SIM_EXPECT(CountResumeKind(log, RequestWire::KindCancel) == 1);
	SIM_EXPECT(CountResumeKind(log, RequestWire::KindAsk) == 0);
	SIM_EXPECT(finalCalls == 1 && finalResult == ResultStatus::invalidData && finalDataChanged);
	SIM_EXPECT(sink.finishes == 1);
}


// Final::DataChanged: true for the error final of code 7, and false for every other error final and for an ok final. The result of the code
// 7 final is invalidData, as its code reads.
void TestDataChangedIsTrueOnlyForCodeSeven() {
	const std::array<uint8, 8> codes{RequestWire::CodeCancelled, RequestWire::CodeNotSupported, RequestWire::CodeInvalidData, RequestWire::CodeBusy,
		RequestWire::CodeTimeout, RequestWire::CodeInvalidParameter, RequestWire::CodeDataChanged, 8};
	for (uint8 code : codes) {
		finalCalls = 0;
		finalDataChanged = false;
		ResumeLog log{};
		Outbox outbox(&log, &RecordResume, nullptr, nullptr);
		ResumeReceiver layer{};
		ResumeReceiver::Handle handle(layer, outbox);
		handle.SetSession(35);
		ResumeSink sink{};
		SIM_EXPECT(SendResumable(handle, sink, nullptr).IsOk());
		const ResumeSession session = ResumeIdentity(log);
		SIM_EXPECT(TakeResumeFinal(layer, session, code, 0));
		SIM_EXPECT(finalCalls == 1);
		SIM_EXPECT(finalDataChanged == (code == RequestWire::CodeDataChanged));
	}

	finalCalls = 0;
	finalDataChanged = false;
	ResumeLog okLog{};
	Outbox okOutbox(&okLog, &RecordResume, nullptr, nullptr);
	ResumeReceiver okLayer{};
	ResumeReceiver::Handle okHandle(okLayer, okOutbox);
	okHandle.SetSession(36);
	ResumeSink okSink{};
	SIM_EXPECT(SendResumable(okHandle, okSink, nullptr).IsOk());
	const ResumeSession okSession = ResumeIdentity(okLog);
	SIM_EXPECT(TakeResumeFinal(okLayer, okSession, RequestWire::CodeOk, static_cast<uint8>(ResumeStatus::done)));
	SIM_EXPECT(finalCalls == 1 && finalResult == ResultStatus::ok && !finalDataChanged);
}


int main() {
	TestDataChangedIsTrueOnlyForCodeSeven();
	TestResumeAtSameSizeAndTagCompletes();
	TestResumeAtRoundsBaseDown();
	TestResumeAtOtherTagEndsWithDataChanged();
	TestResumeAtOtherSizeEndsWithDataChanged();
	return SimFinish("TestVubDownloadResume");
}
