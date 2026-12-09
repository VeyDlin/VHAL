#include "FileSystemDoubles.h"
#include "SimCheck.h"
#include "TransferModel.h"
#include <Drivers/Memory/RandomAccess/IRandomAccessMemory.h>
#include <Protocols/VUB/Files/FileCommands.h>
#include <Protocols/VUB/Files/FileService.h>
#include <Protocols/VUB/Outbox.h>
#include <Protocols/VUB/Requests.h>
#include <Protocols/VUB/Requests/Transfer.h>
#include <Protocols/VUB/Requests/Wire.h>
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/.test/FatFixture.h>
#include <Utilities/FileSystem/Fat/FatFileSystem.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

using namespace VUB;


// The file service over a loopback of the requests layer: a requester lists and gets paths of a FAT image, and the responder serves them with
// a FileService. The bytes the requester's sinks hold must equal the listing or the file. The finals are kept in order, so a test checks the
// status of each request.
//
// A refused request has no transfer, but the requester still gives its sink the final: the sink is finished with size 0. So a refusal is
// checked by its size of 0, not by an unfinished sink.


enum class FileTestCommand : uint8 {
	list = 0x31,
	get = 0x32
};


using FileTestCommands = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<FileTestCommand::list>()
			.Request<FilePathBody>()
			.Reply<FileStatus>()
			.Download()
			.ReplyTimeoutMs(1000)
			.TicketTimeoutMs(10000)
		.Command<FileTestCommand::get>()
			.Request<FilePathBody>()
			.Reply<FileStatus>()
			.Download()
			.ReplyTimeoutMs(1000)
			.TicketTimeoutMs(10000);
}>;


using FileTestService = VUB::FileService<FileTestCommands, FileTestCommand::list, FileTestCommand::get>;


// The service the handlers serve. A rig sets it before its requests run.
inline FileTestService* activeService = nullptr;


void OnFileList(VUB::Ticket<FileTestCommands, FileTestCommand::list> ticket, const FilePathBody& body) {
	activeService->OnList(ticket, body);
}


void OnFileGet(VUB::Ticket<FileTestCommands, FileTestCommand::get> ticket, const FilePathBody& body) {
	activeService->OnGet(ticket, body);
}


struct FileFinal {
	ResultStatus result = ResultStatus::notAvailable;
	FileStatus status = FileStatus::ioError;
};


inline std::array<FileFinal, 4> fileFinals{};
inline std::size_t fileFinalCount = 0;


void OnFileFinal(const VUB::Final<FileStatus, VUB::NoBody>& reply) {
	if (fileFinalCount < fileFinals.size()) {
		fileFinals[fileFinalCount].result = reply.result;
		fileFinals[fileFinalCount].status = reply.status;
	}

	fileFinalCount++;
}


using FileResponder = VUB::RequestsOf<FileTestCommands, VUB::Handlers<VUB::On<FileTestCommand::list, &OnFileList>, VUB::On<FileTestCommand::get, &OnFileGet>>, RequestsOptions{.tickets = 2, .transfers = 2, .partBytes = 50, .askRanges = 4, .transferCrc = true, .transferCrcEngine = CrcEngine::table}>;
using FileRequester = VUB::RequestsOf<FileTestCommands, VUB::Handlers<>, RequestsOptions{.open = 2, .transfers = 2, .partBytes = 50, .askRanges = 4, .transferWindow = 16, .transferCrc = true, .transferCrcEngine = CrcEngine::table}>;


// A random-access memory of the test, the sink's window.
class FileMemory : public IRandomAccessMemory {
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


constexpr std::size_t FileMaxSteps = 120000;


// A requester and a responder on two model lines, with the service on the responder's handlers.
class FileRig {
private:
	ModelLine requesterToResponder;
	ModelLine responderToRequester;
	FileResponder responder;
	FileRequester requester;
	Outbox responderOutbox;
	Outbox requesterOutbox;
	FileRequester::Handle handle;


public:
	FileRig(FileTestService& service, uint32 session) :
		requesterToResponder(session + 1, 0, 0, 0, false),
		responderToRequester(session + 2, 0, 0, 0, false),
		responder(),
		requester(),
		responderOutbox(&responderToRequester, &SendIntoLine, nullptr, nullptr),
		requesterOutbox(&requesterToResponder, &SendIntoLine, nullptr, nullptr),
		handle(requester, requesterOutbox)
	{
		activeService = &service;
		fileFinalCount = 0;
		fileFinals = {};
		handle.SetSession(static_cast<uint16>(session));
	}


	FileRig(const FileRig&) = delete;
	FileRig& operator=(const FileRig&) = delete;


	// Sends a list of path, its listing going into sink. False when the request is not sent.
	bool SendList(std::string_view path, MemorySink& sink) {
		FilePathBody body{};
		if (!SetFilePath(body, path)) {
			return false;
		}

		Result<RequestId> sent = handle.template Send<FileTestCommand::list, &OnFileFinal>(body, sink);
		return sent.IsOk();
	}


	// Sends a get of path, its bytes going into sink. False when the request is not sent.
	bool SendGet(std::string_view path, MemorySink& sink) {
		FilePathBody body{};
		if (!SetFilePath(body, path)) {
			return false;
		}

		Result<RequestId> sent = handle.template Send<FileTestCommand::get, &OnFileFinal>(body, sink);
		return sent.IsOk();
	}


	// Runs the line until the requester has the given number of finals, or the step limit.
	bool RunUntilFinals(std::size_t wanted) {
		for (uint32 step = 0; step < FileMaxSteps && fileFinalCount < wanted; step++) {
			const uint32 nowMs = step + 1;
			requesterToResponder.Deliver(nowMs, [&](std::span<const uint8> packet) {
				(void)responder.Take(Meta{}, packet);
			});
			responderToRequester.Deliver(nowMs, [&](std::span<const uint8> packet) {
				(void)requester.Take(Meta{}, packet);
			});
			responder.Process(nowMs * 1000u, responderOutbox);
			requester.Process(nowMs * 1000u, requesterOutbox);
			for (std::size_t pull = 0; pull < 4; pull++) {
				Meta meta{};
				std::array<uint8, 64> out{};
				Result<std::size_t> produced = responder.Next(meta, std::span<uint8>(out));
				if (produced.IsErr()) {
					break;
				}

				(void)responderOutbox.Send(std::span<const uint8>(out.data(), produced.Value()), meta);
			}
		}

		return fileFinalCount >= wanted;
	}
};


using Fat = FatFileSystem<512, 4, 2, 128, 256, true>;


// The bytes of the memory, from its start to the given size.
std::vector<uint8> MemoryBytes(const FileMemory& memory, std::size_t size) {
	return std::vector<uint8>(memory.bytes.begin(), memory.bytes.begin() + static_cast<std::ptrdiff_t>(size));
}


// The listing of the root of the test image, in the order the image has its entries.
std::vector<uint8> RootListing() {
	std::vector<uint8> expected;
	AppendListingEntry(expected, ListingFlagHasTime, 3, PackedTimeFatImage, "ALPHA.BIN");
	AppendListingEntry(expected, ListingFlagHasTime, 1000, PackedTimeFatImage, "BETA.TXT");
	AppendListingEntry(expected, ListingFlagHasTime, 1234, PackedTimeFatImage, "BIG.BIN");
	AppendListingEntry(expected, static_cast<uint8>(ListingFlagDirectory | ListingFlagHasTime), 0, PackedTimeFatImage, "SUB");
	return expected;
}


// The test image: three files and the directory SUB, which holds GAMMA.BIN.
FatTest::Fixture MakeFixture() {
	return FatTest::Fixture(FileSystemType::fat16, 5000, {
		FatTest::EntrySpec{"ALPHA.BIN", "", {0x61, 0x62, 0x63}, false, false, false, {}},
		FatTest::EntrySpec{"BETA.TXT", "", FilePattern(1000), false, false, false, {}},
		FatTest::EntrySpec{"BIG.BIN", "", FilePattern(1234), false, false, false, {}},
		FatTest::EntrySpec{"SUB", "", {}, true, false, false, {FatTest::EntrySpec{"GAMMA.BIN", "", {1, 2, 3, 4, 5}, false, false, false, {}}}},
	});
}


// A path of FilePathBytes + 1 bytes is refused, and the body keeps its old path.
void TestSetFilePathRefusesLongPath() {
	FilePathBody body{};
	SIM_EXPECT(SetFilePath(body, "/DIR"));
	std::string longPath(FilePathBytes + 1, 'A');
	SIM_EXPECT(!SetFilePath(body, longPath));
	SIM_EXPECT(FilePathView(body) == "/DIR");
}


// A path set into the body is read back from the body's view.
void TestSetFilePathRoundTrip() {
	FilePathBody body{};
	SIM_EXPECT(SetFilePath(body, "/SUB/GAMMA.BIN"));
	SIM_EXPECT(body.size == 14);
	SIM_EXPECT(FilePathView(body) == "/SUB/GAMMA.BIN");
}


// The listing of the root comes through the list command, byte for byte.
void TestListRootOfVolume() {
	FatTest::Fixture fixture = MakeFixture();
	Fat fat;
	SIM_EXPECT(fat.Mount(fixture.disk) == ResultStatus::ok);
	FileTestService service;
	service.SetFileSystem(&fat);
	FileRig rig(service, 11);
	FileMemory memory;
	MemorySink sink(memory, 0, 8192);
	std::vector<uint8> expected = RootListing();
	SIM_EXPECT(rig.SendList("/", sink));
	SIM_EXPECT(rig.RunUntilFinals(1));
	SIM_EXPECT(fileFinalCount == 1);
	SIM_EXPECT(fileFinals[0].result == ResultStatus::ok);
	SIM_EXPECT(fileFinals[0].status == FileStatus::done);
	SIM_EXPECT(sink.Finished());
	SIM_EXPECT(sink.FinalSize() == static_cast<uint32>(expected.size()));
	SIM_EXPECT(MemoryBytes(memory, expected.size()) == expected);
}


// The listing of the subdirectory SUB has its one entry.
void TestListSubdirectory() {
	FatTest::Fixture fixture = MakeFixture();
	Fat fat;
	SIM_EXPECT(fat.Mount(fixture.disk) == ResultStatus::ok);
	FileTestService service;
	service.SetFileSystem(&fat);
	FileRig rig(service, 21);
	FileMemory memory;
	MemorySink sink(memory, 0, 8192);
	std::vector<uint8> expected;
	AppendListingEntry(expected, ListingFlagHasTime, 5, PackedTimeFatImage, "GAMMA.BIN");
	SIM_EXPECT(rig.SendList("/SUB", sink));
	SIM_EXPECT(rig.RunUntilFinals(1));
	SIM_EXPECT(fileFinals[0].status == FileStatus::done);
	SIM_EXPECT(sink.FinalSize() == static_cast<uint32>(expected.size()));
	SIM_EXPECT(MemoryBytes(memory, expected.size()) == expected);
}


// A file of 1234 bytes, which ends a part in the middle, comes through the get byte for byte.
void TestGetMatchesFileBytes() {
	FatTest::Fixture fixture = MakeFixture();
	Fat fat;
	SIM_EXPECT(fat.Mount(fixture.disk) == ResultStatus::ok);
	FileTestService service;
	service.SetFileSystem(&fat);
	FileRig rig(service, 31);
	FileMemory memory;
	MemorySink sink(memory, 0, 8192);
	SIM_EXPECT(rig.SendGet("/BIG.BIN", sink));
	SIM_EXPECT(rig.RunUntilFinals(1));
	SIM_EXPECT(fileFinals[0].result == ResultStatus::ok);
	SIM_EXPECT(fileFinals[0].status == FileStatus::done);
	SIM_EXPECT(sink.Finished());
	SIM_EXPECT(sink.FinalSize() == 1234u);
	SIM_EXPECT(MemoryBytes(memory, 1234) == FilePattern(1234));
}


// The same file through a service that stages its reads in a buffer of 256 bytes, which the 1234 bytes cross several times: the bytes are the
// file's, as without the stage.
void TestGetThroughStageMatchesFileBytes() {
	FatTest::Fixture fixture = MakeFixture();
	Fat fat;
	SIM_EXPECT(fat.Mount(fixture.disk) == ResultStatus::ok);
	std::array<uint8, 256> stage{};
	FileTestService service(stage);
	service.SetFileSystem(&fat);
	FileRig rig(service, 33);
	FileMemory memory;
	MemorySink sink(memory, 0, 8192);
	SIM_EXPECT(rig.SendGet("/BIG.BIN", sink));
	SIM_EXPECT(rig.RunUntilFinals(1));
	SIM_EXPECT(fileFinals[0].result == ResultStatus::ok);
	SIM_EXPECT(fileFinals[0].status == FileStatus::done);
	SIM_EXPECT(sink.FinalSize() == 1234u);
	SIM_EXPECT(MemoryBytes(memory, 1234) == FilePattern(1234));
}


// A get of a missing file is notFound, and no transfer starts.
void TestGetMissingFileIsNotFound() {
	FatTest::Fixture fixture = MakeFixture();
	Fat fat;
	SIM_EXPECT(fat.Mount(fixture.disk) == ResultStatus::ok);
	FileTestService service;
	service.SetFileSystem(&fat);
	FileRig rig(service, 41);
	FileMemory memory;
	MemorySink sink(memory, 0, 8192);
	SIM_EXPECT(rig.SendGet("/NOPE.BIN", sink));
	SIM_EXPECT(rig.RunUntilFinals(1));
	SIM_EXPECT(fileFinals[0].result == ResultStatus::ok);
	SIM_EXPECT(fileFinals[0].status == FileStatus::notFound);
	SIM_EXPECT(sink.FinalSize() == 0u);
}


// A get of a directory is isDirectory.
void TestGetDirectoryIsIsDirectory() {
	FatTest::Fixture fixture = MakeFixture();
	Fat fat;
	SIM_EXPECT(fat.Mount(fixture.disk) == ResultStatus::ok);
	FileTestService service;
	service.SetFileSystem(&fat);
	FileRig rig(service, 51);
	FileMemory memory;
	MemorySink sink(memory, 0, 8192);
	SIM_EXPECT(rig.SendGet("/SUB", sink));
	SIM_EXPECT(rig.RunUntilFinals(1));
	SIM_EXPECT(fileFinals[0].status == FileStatus::isDirectory);
	SIM_EXPECT(sink.FinalSize() == 0u);
}


// A list of a file is notDirectory.
void TestListFileIsNotDirectory() {
	FatTest::Fixture fixture = MakeFixture();
	Fat fat;
	SIM_EXPECT(fat.Mount(fixture.disk) == ResultStatus::ok);
	FileTestService service;
	service.SetFileSystem(&fat);
	FileRig rig(service, 61);
	FileMemory memory;
	MemorySink sink(memory, 0, 8192);
	SIM_EXPECT(rig.SendList("/BETA.TXT", sink));
	SIM_EXPECT(rig.RunUntilFinals(1));
	SIM_EXPECT(fileFinals[0].status == FileStatus::notDirectory);
	SIM_EXPECT(sink.FinalSize() == 0u);
}


// With no volume, both commands answer noVolume.
void TestNoVolumeAnswersNoVolume() {
	FileTestService service;
	FileRig rig(service, 71);
	FileMemory memory;
	MemorySink listSink(memory, 0, 4096);
	MemorySink getSink(memory, 4096, 4096);
	SIM_EXPECT(rig.SendList("/", listSink));
	SIM_EXPECT(rig.SendGet("/BIG.BIN", getSink));
	SIM_EXPECT(rig.RunUntilFinals(2));
	SIM_EXPECT(fileFinals[0].status == FileStatus::noVolume);
	SIM_EXPECT(fileFinals[1].status == FileStatus::noVolume);
}


// An empty path is badPath, for a get and for a list.
void TestEmptyPathIsBadPath() {
	FatTest::Fixture fixture = MakeFixture();
	Fat fat;
	SIM_EXPECT(fat.Mount(fixture.disk) == ResultStatus::ok);
	FileTestService service;
	service.SetFileSystem(&fat);
	FileRig rig(service, 81);
	FileMemory memory;
	MemorySink sink(memory, 0, 8192);
	SIM_EXPECT(rig.SendGet("", sink));
	SIM_EXPECT(rig.RunUntilFinals(1));
	SIM_EXPECT(fileFinals[0].status == FileStatus::badPath);
	SIM_EXPECT(sink.FinalSize() == 0u);
}


// A second get while the first runs is busy at once; the first still delivers its file.
void TestSecondGetWhileRunningIsBusy() {
	FatTest::Fixture fixture = MakeFixture();
	Fat fat;
	SIM_EXPECT(fat.Mount(fixture.disk) == ResultStatus::ok);
	FileTestService service;
	service.SetFileSystem(&fat);
	FileRig rig(service, 91);
	FileMemory firstMemory;
	FileMemory secondMemory;
	MemorySink firstSink(firstMemory, 0, 8192);
	MemorySink secondSink(secondMemory, 0, 8192);
	SIM_EXPECT(rig.SendGet("/BIG.BIN", firstSink));
	SIM_EXPECT(rig.SendGet("/BIG.BIN", secondSink));
	SIM_EXPECT(rig.RunUntilFinals(2));
	SIM_EXPECT(fileFinals[0].status == FileStatus::busy);
	SIM_EXPECT(fileFinals[1].status == FileStatus::done);
	SIM_EXPECT(secondSink.FinalSize() == 0u);
	SIM_EXPECT(MemoryBytes(firstMemory, 1234) == FilePattern(1234));
}


int main() {
	TestSetFilePathRoundTrip();
	TestSetFilePathRefusesLongPath();
	TestListRootOfVolume();
	TestListSubdirectory();
	TestGetMatchesFileBytes();
	TestGetThroughStageMatchesFileBytes();
	TestGetMissingFileIsNotFound();
	TestGetDirectoryIsIsDirectory();
	TestListFileIsNotDirectory();
	TestNoVolumeAnswersNoVolume();
	TestEmptyPathIsBadPath();
	TestSecondGetWhileRunningIsBusy();
	return SimFinish("TestVubFileService");
}
