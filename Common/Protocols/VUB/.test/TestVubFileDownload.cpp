#include "FileSystemDoubles.h"
#include "SimCheck.h"
#include "TransferModel.h"
#include <Drivers/Memory/RandomAccess/IRandomAccessMemory.h>
#include <Protocols/VUB/Files/DirectorySource.h>
#include <Protocols/VUB/Files/FileSystemSource.h>
#include <Protocols/VUB/Outbox.h>
#include <Protocols/VUB/Requests.h>
#include <Protocols/VUB/Requests/Transfer.h>
#include <Protocols/VUB/Requests/Wire.h>
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/.test/FatFixture.h>
#include <Utilities/FileSystem/Fat/FatFileSystem.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <vector>

using namespace VUB;


// A download of a file source and of a directory source, over the requests layer with the table CRC engine on both ends, into a memory
// through MemorySink. The bytes in the memory must equal the file's bytes, or the listing's bytes.


enum class StreamCommand : uint8 {
	read = 0x51
};


enum class StreamStatus : uint8 {
	done = 0
};


struct StreamRead {
	uint8 which = 0;
};


namespace VUB {

template<>
struct BodyOf<StreamRead> {
	static consteval auto Layout() {
		return Fields<StreamRead>()
			.Field<&StreamRead::which>();
	}
};

}


using StreamCommands = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<StreamCommand::read>()
			.Request<StreamRead>()
			.Reply<StreamStatus>()
			.Download()
			.TicketTimeoutMs(10000)
			.ReplyTimeoutMs(1000);
}>;


using StreamTicket = VUB::Ticket<StreamCommands, StreamCommand::read>;


inline StreamTicket heldRead{};
inline bool readHeld = false;
inline std::size_t finalsSeen = 0;
inline ResultStatus finalResultSeen = ResultStatus::notAvailable;


void OnStreamRead(StreamTicket ticket, const StreamRead& body) {
	(void)body;
	heldRead = ticket;
	readHeld = true;
}


void OnStreamFinal(const VUB::Final<StreamStatus, VUB::NoBody>& reply) {
	finalsSeen++;
	finalResultSeen = reply.result;
}


using StreamResponderHandlers = VUB::Handlers<VUB::On<StreamCommand::read, &OnStreamRead>>;

// The responder sends the data with the table engine of the transfer CRC; the requester checks it with the same engine.
using StreamResponder = VUB::RequestsOf<StreamCommands, StreamResponderHandlers, RequestsOptions{.tickets = 1, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferCrc = true, .transferCrcEngine = CrcEngine::table}>;
using StreamRequester = VUB::RequestsOf<StreamCommands, VUB::Handlers<>, RequestsOptions{.open = 2, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferWindow = 16, .transferCrc = true, .transferCrcEngine = CrcEngine::table}>;


// A random-access memory of the test, the sink's window.
class StreamMemory : public IRandomAccessMemory {
public:
	uint32 GetCapacity() const override {
		return static_cast<uint32>(bytes.size());
	}


	ResultStatus Read(uint32 address, std::span<uint8> data) override {
		ResultStatus status = CheckRange(GetCapacity(), address, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		for (std::size_t index = 0; index < data.size(); index++) {
			data[index] = bytes[address + index];
		}

		return ResultStatus::ok;
	}


	ResultStatus Write(uint32 address, std::span<const uint8> data) override {
		ResultStatus status = CheckRange(GetCapacity(), address, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		for (std::size_t index = 0; index < data.size(); index++) {
			bytes[address + index] = data[index];
		}

		return ResultStatus::ok;
	}


	std::array<uint8, 8192> bytes{};
};


// Runs one download over a line that keeps every packet: the responder takes the request, its ticket sends the source, and the requester's
// sink gets the parts. The run stops when the sink has its Finish and the requester its final, or at the step limit.
struct StreamRun {
	bool requesterFinal = false;
	ResultStatus requesterResult = ResultStatus::notAvailable;
	ResultStatus sendError = ResultStatus::ok;
	std::size_t steps = 0;
};


constexpr std::size_t StreamMaxSteps = 120000;


StreamRun RunStreamDownload(ISource& source, MemorySink& sink, uint32 session) {
	StreamRun run{};
	readHeld = false;
	heldRead = StreamTicket{};
	finalsSeen = 0;
	finalResultSeen = ResultStatus::notAvailable;
	ModelLine requesterToResponder(session + 1, 0, 0, 0, false);
	ModelLine responderToRequester(session + 2, 0, 0, 0, false);
	StreamResponder responder{};
	StreamRequester requester{};
	Outbox responderOutbox(&responderToRequester, &SendIntoLine, nullptr, nullptr);
	Outbox requesterOutbox(&requesterToResponder, &SendIntoLine, nullptr, nullptr);
	typename StreamRequester::Handle handle(requester, requesterOutbox);
	handle.SetSession(static_cast<uint16>(session));
	Result<RequestId> sent = handle.template Send<StreamCommand::read, &OnStreamFinal>(StreamRead{0}, sink);
	if (sent.IsErr()) {
		run.sendError = sent.Error();
		return run;
	}

	bool sentData = false;
	std::array<uint8, 64> out{};
	for (std::size_t step = 0; step < StreamMaxSteps && !(sink.Finished() && finalsSeen > 0); step++) {
		const uint32 nowMs = static_cast<uint32>(step + 1);
		requesterToResponder.Deliver(nowMs, [&](std::span<const uint8> packet) {
			(void)responder.Take(Meta{}, packet);
		});
		responderToRequester.Deliver(nowMs, [&](std::span<const uint8> packet) {
			(void)requester.Take(Meta{}, packet);
		});
		responder.Process(nowMs * 1000u, responderOutbox);
		requester.Process(nowMs * 1000u, requesterOutbox);
		if (readHeld && !sentData) {
			sentData = heldRead.Send(source, StreamStatus::done) == ResultStatus::ok;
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


using Fat = FatFileSystem<512, 4, 2, 128, 256, true>;


// The bytes of the sink's memory, from its start to the given size.
std::vector<uint8> MemoryBytes(const StreamMemory& memory, std::size_t size) {
	return std::vector<uint8>(memory.bytes.begin(), memory.bytes.begin() + static_cast<std::ptrdiff_t>(size));
}


// A file of 1234 bytes, which ends a part of 50 bytes in the middle, comes through a FileSystemSource with the bytes equal.
void TestFileSystemSourceDownloadsTheFile() {
	FatTest::Fixture fixture(FileSystemType::fat16, 5000, {
		FatTest::EntrySpec{"BIG.BIN", "", FilePattern(1234), false, false, false, {}},
	});
	Fat fat;
	SIM_EXPECT(fat.Mount(fixture.disk) == ResultStatus::ok);
	FileSystemSource source(fat);
	SIM_EXPECT(source.Open("/BIG.BIN") == ResultStatus::ok);
	StreamMemory memory;
	MemorySink sink(memory, 0, 8192);
	StreamRun run = RunStreamDownload(source, sink, 31);
	SIM_EXPECT(run.sendError == ResultStatus::ok);
	SIM_EXPECT(sink.Finished());
	SIM_EXPECT(sink.FinalResult() == ResultStatus::ok);
	SIM_EXPECT(sink.FinalSize() == 1234u);
	SIM_EXPECT(run.requesterFinal);
	SIM_EXPECT(run.requesterResult == ResultStatus::ok);
	SIM_EXPECT(run.steps < StreamMaxSteps);
	SIM_EXPECT(MemoryBytes(memory, 1234) == FilePattern(1234));
}


// The listing of a directory comes through a DirectorySource: the memory holds the listing's bytes, and the sink's size is the listing's.
void TestDirectorySourceDownloadsTheListing() {
	FatTest::Fixture fixture(FileSystemType::fat16, 5000, {
		FatTest::EntrySpec{"ALPHA.BIN", "", {0x61, 0x62, 0x63}, false, false, false, {}},
		FatTest::EntrySpec{"BETA.TXT", "", FilePattern(1000), false, false, false, {}},
		FatTest::EntrySpec{"SUB", "", {}, true, false, false, {FatTest::EntrySpec{"GAMMA.BIN", "", {1, 2, 3, 4, 5}, false, false, false, {}}}},
	});
	Fat fat;
	SIM_EXPECT(fat.Mount(fixture.disk) == ResultStatus::ok);
	DirectorySource<256> source(fat);
	SIM_EXPECT(source.Open("/") == ResultStatus::ok);
	std::vector<uint8> expected;
	AppendListingEntry(expected, ListingFlagHasTime, 3, PackedTimeFatImage, "ALPHA.BIN");
	AppendListingEntry(expected, ListingFlagHasTime, 1000, PackedTimeFatImage, "BETA.TXT");
	AppendListingEntry(expected, static_cast<uint8>(ListingFlagDirectory | ListingFlagHasTime), 0, PackedTimeFatImage, "SUB");
	StreamMemory memory;
	MemorySink sink(memory, 0, 8192);
	StreamRun run = RunStreamDownload(source, sink, 41);
	SIM_EXPECT(run.sendError == ResultStatus::ok);
	SIM_EXPECT(sink.Finished());
	SIM_EXPECT(sink.FinalResult() == ResultStatus::ok);
	SIM_EXPECT(sink.FinalSize() == static_cast<uint32>(expected.size()));
	SIM_EXPECT(run.requesterFinal);
	SIM_EXPECT(run.requesterResult == ResultStatus::ok);
	SIM_EXPECT(MemoryBytes(memory, expected.size()) == expected);
}


int main() {
	TestFileSystemSourceDownloadsTheFile();
	TestDirectorySourceDownloadsTheListing();
	return SimFinish("TestVubFileDownload");
}
