#include "SimCheck.h"
#include "TransferModel.h"
#include <Drivers/Memory/RandomAccess/IRandomAccessMemory.h>
#include <Protocols/VUB/Outbox.h>
#include <Protocols/VUB/Requests.h>
#include <Protocols/VUB/Requests/ReadAheadSource.h>
#include <Protocols/VUB/Requests/Transfer.h>
#include <Protocols/VUB/Requests/Wire.h>
#include <Protocols/VUB/Requests/WriteBehindSink.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <vector>

using namespace VUB;


// The commit of a received transfer, through the requests layer over a line that keeps every packet. A sink whose Commit answers busy waits for
// the next Process, and the transfer completes only after its Commit is ok: the sink's Finish comes after the last ok Commit, and the requester's
// final after that. A Commit error ends the transfer with that error. The second half runs an upload and a download through a WriteBehindSink and
// a ReadAheadSource, and the bytes that arrive must equal the bytes that were sent.


enum class CommitCommand : uint8 {
	read = 0x71,
	write = 0x72
};


enum class CommitStatus : uint8 {
	done = 0
};


struct CommitRequest {
	uint8 which = 0;
};


namespace VUB {

template<>
struct BodyOf<CommitRequest> {
	static consteval auto Layout() {
		return Fields<CommitRequest>()
			.Field<&CommitRequest::which>();
	}
};

}


using CommitCommands = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<CommitCommand::read>()
			.Request<CommitRequest>()
			.Reply<CommitStatus>()
			.Download()
			.TicketTimeoutMs(10000)
			.ReplyTimeoutMs(1000)
		.Command<CommitCommand::write>()
			.Request<CommitRequest>()
			.Reply<CommitStatus>()
			.Upload()
			.TicketTimeoutMs(10000)
			.ReplyTimeoutMs(1000);
}>;


using CommitDownloadTicket = VUB::Ticket<CommitCommands, CommitCommand::read>;
using CommitUploadTicket = VUB::Ticket<CommitCommands, CommitCommand::write>;


// The responder's handlers keep the ticket of the request; the run gives the transfer on it after the Take that ran the handler.
inline CommitDownloadTicket heldDownload{};
inline bool downloadHeld = false;
inline CommitUploadTicket heldUpload{};
inline bool uploadHeld = false;
inline std::size_t finalsSeen = 0;
inline ResultStatus finalResultSeen = ResultStatus::notAvailable;


void OnCommitRead(CommitDownloadTicket ticket, const CommitRequest& body) {
	(void)body;
	heldDownload = ticket;
	downloadHeld = true;
}


void OnCommitWrite(CommitUploadTicket ticket, const CommitRequest& body) {
	(void)body;
	heldUpload = ticket;
	uploadHeld = true;
}


void OnCommitFinal(const VUB::Final<CommitStatus, VUB::NoBody>& reply) {
	finalsSeen++;
	finalResultSeen = reply.result;
}


using CommitResponderHandlers = VUB::Handlers<VUB::On<CommitCommand::read, &OnCommitRead>, VUB::On<CommitCommand::write, &OnCommitWrite>>;

// The responder and the requester of both directions, with the CRC-32 of the transfer, so the read back of the CRC goes through the sink too.
using CommitResponder = VUB::RequestsOf<CommitCommands, CommitResponderHandlers, RequestsOptions{.tickets = 1, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferCrc = true}>;
using CommitRequester = VUB::RequestsOf<CommitCommands, VUB::Handlers<>, RequestsOptions{.open = 2, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferWindow = 16, .transferCrc = true}>;


// A random-access memory of the test: the source of the bytes that are sent, and the destination of the bytes that arrive.
class TransferMemory : public IRandomAccessMemory {
public:
	uint32 GetCapacity() const override {
		return static_cast<uint32>(bytes.size());
	}


	ResultStatus Read(uint32 address, std::span<uint8> data) override {
		if (static_cast<std::size_t>(address) + data.size() > bytes.size()) {
			return ResultStatus::outOfRange;
		}

		for (std::size_t index = 0; index < data.size(); index++) {
			data[index] = bytes[address + index];
		}

		return ResultStatus::ok;
	}


	ResultStatus Write(uint32 address, std::span<const uint8> data) override {
		if (static_cast<std::size_t>(address) + data.size() > bytes.size()) {
			return ResultStatus::outOfRange;
		}

		for (std::size_t index = 0; index < data.size(); index++) {
			bytes[address + index] = data[index];
		}

		return ResultStatus::ok;
	}


	std::array<uint8, 8192> bytes{};
};


// A sink that keeps its bytes in an array. Its Commit answers busy commitBusy times, then commitStatus. The counts are read by the checks: the
// number of Commit calls, the ok Commits, and the ok Commits that came before the Finish.
class CommitSink : public ISink {
public:
	ResultStatus Write(uint32 offset, std::span<const uint8> bytes) override {
		if (static_cast<std::size_t>(offset) + bytes.size() > image.size()) {
			return ResultStatus::outOfRange;
		}

		for (std::size_t index = 0; index < bytes.size(); index++) {
			image[offset + index] = bytes[index];
		}

		return ResultStatus::ok;
	}


	ResultStatus Commit() override {
		commitCalls++;
		if (commitBusy > 0) {
			commitBusy--;
			return ResultStatus::busy;
		}

		if (commitStatus != ResultStatus::ok) {
			return commitStatus;
		}

		commitOks++;
		return ResultStatus::ok;
	}


	void Finish(ResultStatus result, uint32 size, Result<uint32> crc) override {
		(void)crc;
		finishCalls++;
		finishResult = result;
		finishSize = size;
		commitOksAtFinish = commitOks;
	}


	bool Finished() const {
		return finishCalls > 0;
	}


	std::array<uint8, 8192> image{};
	std::size_t commitBusy = 0;
	ResultStatus commitStatus = ResultStatus::ok;
	std::size_t commitCalls = 0;
	std::size_t commitOks = 0;
	std::size_t commitOksAtFinish = 0;
	std::size_t finishCalls = 0;
	ResultStatus finishResult = ResultStatus::notAvailable;
	uint32 finishSize = 0;
};


// The result of one run: the requester's final and its result, and the steps taken.
struct CommitRun {
	bool requesterFinal = false;
	ResultStatus requesterResult = ResultStatus::notAvailable;
	std::size_t steps = 0;
};


// The steps of a run: each step is 1 ms. A run that gets its end within the limit is counted by its steps, so a hang fails the check.
constexpr std::size_t CommitMaxSteps = 120000;


// Runs one download: the responder's ticket sends the source, and the requester's sink gets the parts. The run stops when done says the sink has
// its Finish and the requester has its final, or at the step limit. done is the check of the sink, since a decorator has no Finished of its own.
template<typename DoneT>
CommitRun RunCommitDownload(ISource& source, ISink& sink, DoneT done, uint32 session) {
	CommitRun run{};
	downloadHeld = false;
	heldDownload = CommitDownloadTicket{};
	finalsSeen = 0;
	finalResultSeen = ResultStatus::notAvailable;
	ModelLine requesterToResponder(session + 1, 0, 0, 0, false);
	ModelLine responderToRequester(session + 2, 0, 0, 0, false);
	CommitResponder responder{};
	CommitRequester requester{};
	Outbox responderOutbox(&responderToRequester, &SendIntoLine, nullptr, nullptr);
	Outbox requesterOutbox(&requesterToResponder, &SendIntoLine, nullptr, nullptr);
	typename CommitRequester::Handle handle(requester, requesterOutbox);
	handle.SetSession(static_cast<uint16>(session));
	Result<RequestId> sent = handle.template Send<CommitCommand::read, &OnCommitFinal>(CommitRequest{0}, sink);
	if (sent.IsErr()) {
		return run;
	}

	bool sentData = false;
	std::array<uint8, 64> out{};
	for (std::size_t step = 0; step < CommitMaxSteps && !(done() && finalsSeen > 0); step++) {
		const uint32 nowMs = static_cast<uint32>(step + 1);
		requesterToResponder.Deliver(nowMs, [&](std::span<const uint8> packet) {
			(void)responder.Take(Meta{}, packet);
		});
		responderToRequester.Deliver(nowMs, [&](std::span<const uint8> packet) {
			(void)requester.Take(Meta{}, packet);
		});
		responder.Process(nowMs * 1000u, responderOutbox);
		requester.Process(nowMs * 1000u, requesterOutbox);
		if (downloadHeld && !sentData) {
			sentData = heldDownload.Send(source, CommitStatus::done) == ResultStatus::ok;
		}

		for (std::size_t pull = 0; pull < 4; pull++) {
			Meta meta{};
			Result<std::size_t> produced = responder.Next(meta, std::span<uint8>(out));
			if (produced.IsErr()) {
				break;
			}

			(void)responderOutbox.Send(std::span<const uint8>(out.data(), produced.Value()), meta);
		}

		run.steps = step + 1;
	}

	run.requesterFinal = finalsSeen == 1;
	run.requesterResult = finalResultSeen;
	return run;
}


// Runs one upload: the requester sends the source, and the responder's ticket receives it into the sink. The run stops when done says the sink has
// its Finish and the requester has its final, or at the step limit.
template<typename DoneT>
CommitRun RunCommitUpload(ISource& source, ISink& sink, DoneT done, uint32 session) {
	CommitRun run{};
	uploadHeld = false;
	heldUpload = CommitUploadTicket{};
	finalsSeen = 0;
	finalResultSeen = ResultStatus::notAvailable;
	ModelLine requesterToResponder(session + 1, 0, 0, 0, false);
	ModelLine responderToRequester(session + 2, 0, 0, 0, false);
	CommitResponder responder{};
	CommitRequester requester{};
	Outbox responderOutbox(&responderToRequester, &SendIntoLine, nullptr, nullptr);
	Outbox requesterOutbox(&requesterToResponder, &SendIntoLine, nullptr, nullptr);
	typename CommitRequester::Handle handle(requester, requesterOutbox);
	handle.SetSession(static_cast<uint16>(session));
	Result<RequestId> sent = handle.template Send<CommitCommand::write, &OnCommitFinal>(CommitRequest{0}, source);
	if (sent.IsErr()) {
		return run;
	}

	bool received = false;
	std::array<uint8, 64> out{};
	for (std::size_t step = 0; step < CommitMaxSteps && !(done() && finalsSeen > 0); step++) {
		const uint32 nowMs = static_cast<uint32>(step + 1);
		requesterToResponder.Deliver(nowMs, [&](std::span<const uint8> packet) {
			(void)responder.Take(Meta{}, packet);
		});
		responderToRequester.Deliver(nowMs, [&](std::span<const uint8> packet) {
			(void)requester.Take(Meta{}, packet);
		});
		responder.Process(nowMs * 1000u, responderOutbox);
		requester.Process(nowMs * 1000u, requesterOutbox);
		if (uploadHeld && !received) {
			received = heldUpload.Receive(sink, CommitStatus::done) == ResultStatus::ok;
		}

		for (std::size_t pull = 0; pull < 4; pull++) {
			Meta meta{};
			Result<std::size_t> produced = requester.Next(meta, std::span<uint8>(out));
			if (produced.IsErr()) {
				break;
			}

			(void)requesterOutbox.Send(std::span<const uint8>(out.data(), produced.Value()), meta);
		}

		run.steps = step + 1;
	}

	run.requesterFinal = finalsSeen == 1;
	run.requesterResult = finalResultSeen;
	return run;
}


// The bytes of a pattern, which the source of the transfers holds.
std::vector<uint8> PatternBytes(uint32 size) {
	std::vector<uint8> bytes(size);
	for (uint32 index = 0; index < size; index++) {
		bytes[index] = static_cast<uint8>(index * 13U + 1U);
	}

	return bytes;
}


// True when the first size bytes of the image are the bytes given.
bool ImageEquals(const std::array<uint8, 8192>& image, const std::vector<uint8>& expected) {
	return std::equal(expected.begin(), expected.end(), image.begin());
}


// A download whose sink's Commit is busy twice: the sink finishes after its ok Commit, which is the third, and the requester gets its final ok after it.
void TestDownloadCommitBusyDelaysTheFinish() {
	const std::vector<uint8> bytes = PatternBytes(1234);
	TransferMemory memory;
	std::copy(bytes.begin(), bytes.end(), memory.bytes.begin());
	MemorySource source(memory, 0, 1234, 1);
	CommitSink sink;
	sink.commitBusy = 2;
	CommitRun run = RunCommitDownload(source, sink, [&]() { return sink.Finished(); }, 61);
	SIM_EXPECT(run.steps < CommitMaxSteps);
	SIM_EXPECT(sink.finishCalls == 1U);
	SIM_EXPECT(sink.finishResult == ResultStatus::ok);
	SIM_EXPECT(sink.finishSize == 1234U);
	SIM_EXPECT(sink.commitCalls == 3U);
	SIM_EXPECT(sink.commitOksAtFinish == 1U);
	SIM_EXPECT(run.requesterFinal);
	SIM_EXPECT(run.requesterResult == ResultStatus::ok);
	SIM_EXPECT(ImageEquals(sink.image, bytes));
}


// An upload whose sink's Commit is busy twice: the responder's sink finishes after its ok Commit, and the requester's final is ok.
void TestUploadCommitBusyDelaysTheFinish() {
	const std::vector<uint8> bytes = PatternBytes(1234);
	TransferMemory memory;
	std::copy(bytes.begin(), bytes.end(), memory.bytes.begin());
	MemorySource source(memory, 0, 1234, 1);
	CommitSink sink;
	sink.commitBusy = 2;
	CommitRun run = RunCommitUpload(source, sink, [&]() { return sink.Finished(); }, 62);
	SIM_EXPECT(run.steps < CommitMaxSteps);
	SIM_EXPECT(sink.finishCalls == 1U);
	SIM_EXPECT(sink.finishResult == ResultStatus::ok);
	SIM_EXPECT(sink.finishSize == 1234U);
	SIM_EXPECT(sink.commitCalls == 3U);
	SIM_EXPECT(sink.commitOksAtFinish == 1U);
	SIM_EXPECT(run.requesterFinal);
	SIM_EXPECT(run.requesterResult == ResultStatus::ok);
	SIM_EXPECT(ImageEquals(sink.image, bytes));
}


// A download whose sink's Commit fails: the sink's Finish gets that error, and the transfer does not complete.
void TestDownloadCommitErrorEndsTheTransfer() {
	const std::vector<uint8> bytes = PatternBytes(1234);
	TransferMemory memory;
	std::copy(bytes.begin(), bytes.end(), memory.bytes.begin());
	MemorySource source(memory, 0, 1234, 1);
	CommitSink sink;
	sink.commitStatus = ResultStatus::writeError;
	CommitRun run = RunCommitDownload(source, sink, [&]() { return sink.Finished(); }, 63);
	SIM_EXPECT(sink.finishCalls == 1U);
	SIM_EXPECT(sink.finishResult == ResultStatus::writeError);
	SIM_EXPECT(sink.commitOksAtFinish == 0U);
	SIM_EXPECT(run.requesterResult != ResultStatus::ok);
}


// An upload whose sink's Commit fails: the sink's Finish gets that error, and the requester's final is not ok.
void TestUploadCommitErrorEndsTheTransfer() {
	const std::vector<uint8> bytes = PatternBytes(1234);
	TransferMemory memory;
	std::copy(bytes.begin(), bytes.end(), memory.bytes.begin());
	MemorySource source(memory, 0, 1234, 1);
	CommitSink sink;
	sink.commitStatus = ResultStatus::writeError;
	CommitRun run = RunCommitUpload(source, sink, [&]() { return sink.Finished(); }, 64);
	SIM_EXPECT(sink.finishCalls == 1U);
	SIM_EXPECT(sink.finishResult == ResultStatus::writeError);
	SIM_EXPECT(sink.commitOksAtFinish == 0U);
	SIM_EXPECT(run.requesterFinal);
	SIM_EXPECT(run.requesterResult != ResultStatus::ok);
}


// A download through a ReadAheadSource and an upload through a WriteBehindSink, both with stages smaller than the data: the bytes that arrive are
// the bytes that were sent. The upload's CRC is read back through the decorator, so its run is flushed before the read back.
void TestDecoratedTransfersArriveIdentical() {
	const std::vector<uint8> bytes = PatternBytes(1234);

	TransferMemory sourceMemory;
	std::copy(bytes.begin(), bytes.end(), sourceMemory.bytes.begin());
	MemorySource plainSource(sourceMemory, 0, 1234, 1);
	std::array<uint8, 256> readStage{};
	ReadAheadSource readAhead(plainSource, readStage);
	CommitSink downloadSink;
	CommitRun downloadRun = RunCommitDownload(readAhead, downloadSink, [&]() { return downloadSink.Finished(); }, 65);
	SIM_EXPECT(downloadRun.requesterFinal);
	SIM_EXPECT(downloadRun.requesterResult == ResultStatus::ok);
	SIM_EXPECT(ImageEquals(downloadSink.image, bytes));

	TransferMemory destinationMemory;
	MemorySink plainSink(destinationMemory, 0, 8192);
	std::array<uint8, 256> writeStage{};
	WriteBehindSink writeBehind(plainSink, writeStage);
	CommitRun run = RunCommitUpload(plainSource, writeBehind, [&]() { return plainSink.Finished(); }, 66);
	SIM_EXPECT(run.requesterFinal);
	SIM_EXPECT(run.requesterResult == ResultStatus::ok);
	SIM_EXPECT(plainSink.Finished());
	SIM_EXPECT(plainSink.FinalResult() == ResultStatus::ok);
	SIM_EXPECT(plainSink.FinalSize() == 1234U);
	SIM_EXPECT(std::equal(bytes.begin(), bytes.end(), destinationMemory.bytes.begin()));
}


int main() {
	TestDownloadCommitBusyDelaysTheFinish();
	TestUploadCommitBusyDelaysTheFinish();
	TestDownloadCommitErrorEndsTheTransfer();
	TestUploadCommitErrorEndsTheTransfer();
	TestDecoratedTransfersArriveIdentical();
	return SimFinish("TestVubTransferCommit");
}
