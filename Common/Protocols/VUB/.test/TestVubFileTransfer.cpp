#include "SimCheck.h"
#include "TransferModel.h"
#include <Protocols/VUB/Outbox.h>
#include <Protocols/VUB/PC/FileSink.h>
#include <Protocols/VUB/PC/FileSource.h>
#include <Protocols/VUB/Requests.h>
#include <Protocols/VUB/Requests/Transfer.h>
#include <Protocols/VUB/Requests/Wire.h>
#include <Utilities/Checksum/CRC/Preset/Crc32IsoHdlc.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <vector>

using namespace VUB;
using VUB::PC::FileSink;
using VUB::PC::FileSource;


// The PC files of the transfers. A FileSource and a FileSink run through the transfer models of the requests layer, over a line that keeps
// every packet, so the bytes at the end must equal the bytes of the source file. The second half checks the two classes on their own: the
// tag, the CRC and the error paths. Every file is made under the temporary directory, and removed when its test ends.


enum class FileCommand : uint8 {
	read = 0x43,
	write = 0x44
};


enum class FileStatus : uint8 {
	done = 0
};


struct FileRequest {
	uint8 which = 0;
};


namespace VUB {

template<>
struct BodyOf<FileRequest> {
	static consteval auto Layout() {
		return Fields<FileRequest>()
			.Field<&FileRequest::which>();
	}
};

}


using FileCommands = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<FileCommand::read>()
			.Request<FileRequest>()
			.Reply<FileStatus>()
			.Download()
			.TicketTimeoutMs(10000)
			.ReplyTimeoutMs(1000)
		.Command<FileCommand::write>()
			.Request<FileRequest>()
			.Reply<FileStatus>()
			.Upload()
			.TicketTimeoutMs(10000)
			.ReplyTimeoutMs(1000);
}>;


using FileDownloadTicket = VUB::Ticket<FileCommands, FileCommand::read>;
using FileUploadTicket = VUB::Ticket<FileCommands, FileCommand::write>;


// The responder's handlers keep the ticket of the request; the run gives the transfer on it after the Take that ran the handler.
inline FileDownloadTicket heldDownload{};
inline bool downloadHeld = false;
inline FileUploadTicket heldUpload{};
inline bool uploadHeld = false;
inline std::size_t finalsSeen = 0;
inline ResultStatus finalResultSeen = ResultStatus::notAvailable;


void OnFileRead(FileDownloadTicket ticket, const FileRequest& body) {
	(void)body;
	heldDownload = ticket;
	downloadHeld = true;
}


void OnFileWrite(FileUploadTicket ticket, const FileRequest& body) {
	(void)body;
	heldUpload = ticket;
	uploadHeld = true;
}


void OnFileFinal(const VUB::Final<FileStatus, VUB::NoBody>& reply) {
	finalsSeen++;
	finalResultSeen = reply.result;
}


using FileResponderHandlers = VUB::Handlers<VUB::On<FileCommand::read, &OnFileRead>, VUB::On<FileCommand::write, &OnFileWrite>>;

// The responder of a download and of an upload, with and without the CRC-32 of the transfer.
using FileResponder = VUB::RequestsOf<FileCommands, FileResponderHandlers, RequestsOptions{.tickets = 1, .transfers = 1, .partBytes = 50, .askRanges = 4}>;
using FileResponderCrc = VUB::RequestsOf<FileCommands, FileResponderHandlers, RequestsOptions{.tickets = 1, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferCrc = true}>;

// The requester of a download (it receives into the sink) and of an upload (it sends the source), with and without the CRC-32.
using FileRequester = VUB::RequestsOf<FileCommands, VUB::Handlers<>, RequestsOptions{.open = 2, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferWindow = 16}>;
using FileRequesterCrc = VUB::RequestsOf<FileCommands, VUB::Handlers<>, RequestsOptions{.open = 2, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferWindow = 16, .transferCrc = true}>;

// The same two with the table engine of the transfer CRC (RequestsOptions::transferCrcEngine). The wire is the same, so each end may use its own engine.
using FileResponderCrcTable = VUB::RequestsOf<FileCommands, FileResponderHandlers, RequestsOptions{.tickets = 1, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferCrc = true, .transferCrcEngine = CrcEngine::table}>;
using FileRequesterCrcTable = VUB::RequestsOf<FileCommands, VUB::Handlers<>, RequestsOptions{.open = 2, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferWindow = 16, .transferCrc = true, .transferCrcEngine = CrcEngine::table}>;

// The same two with the slicing engine: eight bytes per step, the other engine of the wire-compatible set.
using FileResponderCrcSlicing = VUB::RequestsOf<FileCommands, FileResponderHandlers, RequestsOptions{.tickets = 1, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferCrc = true, .transferCrcEngine = CrcEngine::slicing}>;
using FileRequesterCrcSlicing = VUB::RequestsOf<FileCommands, VUB::Handlers<>, RequestsOptions{.open = 2, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferWindow = 16, .transferCrc = true, .transferCrcEngine = CrcEngine::slicing}>;


// The result of one run: the requester's final and its result, the send's error when the request was refused, and the steps taken.
struct FileRun {
	bool requesterFinal = false;
	ResultStatus requesterResult = ResultStatus::notAvailable;
	ResultStatus sendError = ResultStatus::ok;
	std::size_t steps = 0;
};


// The steps of a run: each step is 1 ms. A run that gets its end within the limit is counted by its steps, so a hang fails the check.
constexpr std::size_t FileMaxSteps = 120000;


// Runs one download over a line that keeps every packet: the responder takes the request, its ticket sends the file, and the requester's
// sink gets the parts. The run stops when the sink has its Finish and the requester its final, or at the step limit.
template<typename RequesterT, typename ResponderT>
FileRun RunDownload(FileSource& source, FileSink& sink, uint32 session) {
	FileRun run{};
	downloadHeld = false;
	heldDownload = FileDownloadTicket{};
	finalsSeen = 0;
	finalResultSeen = ResultStatus::notAvailable;
	ModelLine requesterToResponder(session + 1, 0, 0, 0, false);
	ModelLine responderToRequester(session + 2, 0, 0, 0, false);
	ResponderT responder{};
	RequesterT requester{};
	Outbox responderOutbox(&responderToRequester, &SendIntoLine, nullptr, nullptr);
	Outbox requesterOutbox(&requesterToResponder, &SendIntoLine, nullptr, nullptr);
	typename RequesterT::Handle handle(requester, requesterOutbox);
	handle.SetSession(static_cast<uint16>(session));
	Result<RequestId> sent = handle.template Send<FileCommand::read, &OnFileFinal>(FileRequest{0}, sink);
	if (sent.IsErr()) {
		run.sendError = sent.Error();
		return run;
	}

	bool sentData = false;
	std::array<uint8, 64> out{};
	for (std::size_t step = 0; step < FileMaxSteps && !(sink.Finished() && finalsSeen > 0); step++) {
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
			sentData = heldDownload.Send(source, FileStatus::done) == ResultStatus::ok;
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


// Runs one upload over a line that keeps every packet: the requester sends the file, and the responder's ticket receives it into the sink.
// The run stops when the sink has its Finish and the requester its final, or at the step limit.
template<typename RequesterT, typename ResponderT>
FileRun RunUpload(FileSource& source, FileSink& sink, uint32 session) {
	FileRun run{};
	uploadHeld = false;
	heldUpload = FileUploadTicket{};
	finalsSeen = 0;
	finalResultSeen = ResultStatus::notAvailable;
	ModelLine requesterToResponder(session + 1, 0, 0, 0, false);
	ModelLine responderToRequester(session + 2, 0, 0, 0, false);
	ResponderT responder{};
	RequesterT requester{};
	Outbox responderOutbox(&responderToRequester, &SendIntoLine, nullptr, nullptr);
	Outbox requesterOutbox(&requesterToResponder, &SendIntoLine, nullptr, nullptr);
	typename RequesterT::Handle handle(requester, requesterOutbox);
	handle.SetSession(static_cast<uint16>(session));
	Result<RequestId> sent = handle.template Send<FileCommand::write, &OnFileFinal>(FileRequest{0}, source);
	if (sent.IsErr()) {
		run.sendError = sent.Error();
		return run;
	}

	bool received = false;
	std::array<uint8, 64> out{};
	for (std::size_t step = 0; step < FileMaxSteps && !(sink.Finished() && finalsSeen > 0); step++) {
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
			received = heldUpload.Receive(sink, FileStatus::done) == ResultStatus::ok;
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


// The files of one test: they are removed when the test ends, whether it passes or not. The test declares it before its file objects, so
// the objects close their files first.
class TestFiles {
public:
	TestFiles() = default;


	TestFiles(const TestFiles&) = delete;
	TestFiles& operator=(const TestFiles&) = delete;


	~TestFiles() {
		for (const std::filesystem::path& path : paths) {
			std::error_code error;
			std::filesystem::remove(path, error);
		}
	}


	std::filesystem::path Make(const std::string& name) {
		std::filesystem::path path = std::filesystem::temp_directory_path() / ("vub-file-transfer-" + name + ".bin");
		paths.push_back(path);
		return path;
	}


private:
	std::vector<std::filesystem::path> paths;
};


// The bytes of a file of the given size: the byte of the transfer's pattern at each offset.
std::vector<uint8> PatternBytes(uint32 size) {
	std::vector<uint8> bytes(size);
	for (uint32 index = 0; index < size; index++) {
		bytes[index] = ModelByte(index);
	}

	return bytes;
}


void WriteBytes(const std::filesystem::path& path, const std::vector<uint8>& bytes) {
	std::ofstream out(path, std::ios::out | std::ios::binary | std::ios::trunc);
	out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}


std::vector<uint8> ReadBytes(const std::filesystem::path& path) {
	std::error_code error;
	const std::uintmax_t size = std::filesystem::file_size(path, error);
	if (error) {
		return {};
	}

	std::vector<uint8> bytes(static_cast<std::size_t>(size));
	std::ifstream in(path, std::ios::in | std::ios::binary);
	in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
	return bytes;
}


// A download of 5000 bytes (100 parts of 50) from a file into a file, with the bytes equal and the sink's result ok.
template<typename RequesterT, typename ResponderT>
void CheckDownloadFile(uint32 session, bool crc) {
	TestFiles files;
	const std::filesystem::path sourcePath = files.Make("download-source");
	const std::filesystem::path sinkPath = files.Make("download-sink");
	const std::vector<uint8> bytes = PatternBytes(5000);
	WriteBytes(sourcePath, bytes);
	FileSource source(sourcePath);
	SIM_EXPECT(source.Open() == ResultStatus::ok);
	FileSink sink(sinkPath);
	SIM_EXPECT(sink.Open() == ResultStatus::ok);
	FileRun run = RunDownload<RequesterT, ResponderT>(source, sink, session);
	SIM_EXPECT(run.sendError == ResultStatus::ok);
	SIM_EXPECT(sink.Finished());
	SIM_EXPECT(sink.FinalResult() == ResultStatus::ok);
	SIM_EXPECT(sink.FinalSize() == 5000u);
	SIM_EXPECT(run.requesterFinal);
	SIM_EXPECT(run.requesterResult == ResultStatus::ok);
	SIM_EXPECT(run.steps < FileMaxSteps);
	if (crc) {
		SIM_EXPECT(sink.FinalCrc().IsOk());
		SIM_EXPECT(sink.FinalCrc().Value() == static_cast<uint32>(Checksum::Crc32IsoHdlc::Calculate(std::span<const uint8>(bytes))));
	}

	SIM_EXPECT(ReadBytes(sinkPath) == bytes);
}


// An upload of 5000 bytes from a file into a file, with the bytes equal and the responder's result ok.
template<typename RequesterT, typename ResponderT>
void CheckUploadFile(uint32 session, bool crc) {
	TestFiles files;
	const std::filesystem::path sourcePath = files.Make("upload-source");
	const std::filesystem::path sinkPath = files.Make("upload-sink");
	const std::vector<uint8> bytes = PatternBytes(5000);
	WriteBytes(sourcePath, bytes);
	FileSource source(sourcePath);
	SIM_EXPECT(source.Open() == ResultStatus::ok);
	FileSink sink(sinkPath);
	SIM_EXPECT(sink.Open() == ResultStatus::ok);
	FileRun run = RunUpload<RequesterT, ResponderT>(source, sink, session);
	SIM_EXPECT(run.sendError == ResultStatus::ok);
	SIM_EXPECT(sink.Finished());
	SIM_EXPECT(sink.FinalResult() == ResultStatus::ok);
	SIM_EXPECT(sink.FinalSize() == 5000u);
	SIM_EXPECT(run.requesterFinal);
	SIM_EXPECT(run.requesterResult == ResultStatus::ok);
	SIM_EXPECT(run.steps < FileMaxSteps);
	if (crc) {
		SIM_EXPECT(sink.FinalCrc().IsOk());
		SIM_EXPECT(sink.FinalCrc().Value() == static_cast<uint32>(Checksum::Crc32IsoHdlc::Calculate(std::span<const uint8>(bytes))));
	}

	SIM_EXPECT(ReadBytes(sinkPath) == bytes);
}


// The whole download through the model, into a file, with the bytes equal.
void TestDownloadFileIntoFile() {
	CheckDownloadFile<FileRequester, FileResponder>(11, false);
}


// The same download with TransferCrc on: the sink's CRC is the CRC-32 of the file, and the sink's ReadBack checked each part.
void TestDownloadFileWithCrc() {
	CheckDownloadFile<FileRequesterCrc, FileResponderCrc>(12, true);
}


// The whole upload through the model, from a file into a file, with the bytes equal.
void TestUploadFileFromFile() {
	CheckUploadFile<FileRequester, FileResponder>(13, false);
}


// The same upload with TransferCrc on.
void TestUploadFileWithCrc() {
	CheckUploadFile<FileRequesterCrc, FileResponderCrc>(14, true);
}


// The download with the table engine on the responder and bitwise on the requester: the sink gets the CRC-32 of the file, which the table engine sent.
void TestDownloadTableResponderBitwiseRequester() {
	CheckDownloadFile<FileRequesterCrc, FileResponderCrcTable>(15, true);
}


// The download with bitwise on the responder and the table engine on the requester: the requester's ReadBack and its FINAL check agree with the sender's CRC.
void TestDownloadBitwiseResponderTableRequester() {
	CheckDownloadFile<FileRequesterCrcTable, FileResponderCrc>(16, true);
}


// The upload with the table engine on the requester and bitwise on the responder: the responder checks the CRC-32 that the table engine computed.
void TestUploadTableRequesterBitwiseResponder() {
	CheckUploadFile<FileRequesterCrcTable, FileResponderCrc>(17, true);
}


// The upload with bitwise on the requester and the table engine on the responder.
void TestUploadBitwiseRequesterTableResponder() {
	CheckUploadFile<FileRequesterCrc, FileResponderCrcTable>(18, true);
}


// The download and the upload with the table engine on both ends.
void TestTableOnBothEnds() {
	CheckDownloadFile<FileRequesterCrcTable, FileResponderCrcTable>(19, true);
	CheckUploadFile<FileRequesterCrcTable, FileResponderCrcTable>(20, true);
}


// The download with the slicing engine on the responder and the table engine on the requester.
void TestDownloadSlicingResponderTableRequester() {
	CheckDownloadFile<FileRequesterCrcTable, FileResponderCrcSlicing>(21, true);
}


// The upload with the slicing engine on the requester and the table engine on the responder.
void TestUploadSlicingRequesterTableResponder() {
	CheckUploadFile<FileRequesterCrcSlicing, FileResponderCrcTable>(22, true);
}


// The download with bitwise on the responder and the slicing engine on the requester: the requester's ReadBack and FINAL check the sender's CRC.
void TestDownloadBitwiseResponderSlicingRequester() {
	CheckDownloadFile<FileRequesterCrcSlicing, FileResponderCrc>(23, true);
}


// The upload with the slicing engine on the requester and bitwise on the responder: the responder checks the CRC-32 that slicing computed.
void TestUploadSlicingRequesterBitwiseResponder() {
	CheckUploadFile<FileRequesterCrcSlicing, FileResponderCrc>(24, true);
}


// The download and the upload with the slicing engine on both ends.
void TestSlicingOnBothEnds() {
	CheckDownloadFile<FileRequesterCrcSlicing, FileResponderCrcSlicing>(25, true);
	CheckUploadFile<FileRequesterCrcSlicing, FileResponderCrcSlicing>(26, true);
}


// A FileSink that holds bytes from an earlier attempt keeps them when it is opened again: a resume starts with what is on the disk.
void TestSinkOpenKeepsBytes() {
	TestFiles files;
	const std::filesystem::path sinkPath = files.Make("resume");
	const std::vector<uint8> bytes = PatternBytes(64);
	{
		FileSink first(sinkPath);
		SIM_EXPECT(first.Open() == ResultStatus::ok);
		SIM_EXPECT(first.Write(0, std::span<const uint8>(bytes.data(), 32)) == ResultStatus::ok);
		first.Finish(ResultStatus::timeout, 64, ResultStatus::notSupported);
		SIM_EXPECT(first.FinalResult() == ResultStatus::timeout);
	}

	FileSink second(sinkPath);
	SIM_EXPECT(second.Open() == ResultStatus::ok);
	std::vector<uint8> kept(32);
	SIM_EXPECT(second.ReadBack(0, std::span<uint8>(kept)) == ResultStatus::ok);
	SIM_EXPECT(std::equal(kept.begin(), kept.end(), bytes.begin()));
	SIM_EXPECT(std::filesystem::file_size(sinkPath) == 32u);
}


// A sink that ends ok truncates the file to the size of the data: bytes past it are removed.
void TestSinkOkTruncatesToSize() {
	TestFiles files;
	const std::filesystem::path sinkPath = files.Make("truncate");
	const std::vector<uint8> bytes = PatternBytes(100);
	FileSink sink(sinkPath);
	SIM_EXPECT(sink.Open() == ResultStatus::ok);
	SIM_EXPECT(sink.Write(0, std::span<const uint8>(bytes)) == ResultStatus::ok);
	sink.Finish(ResultStatus::ok, 60, ResultStatus::notSupported);
	SIM_EXPECT(sink.FinalResult() == ResultStatus::ok);
	SIM_EXPECT(sink.FinalSize() == 60u);
	SIM_EXPECT(std::filesystem::file_size(sinkPath) == 60u);
}


// The tag of a FileSource changes when its file is rewritten: here the content and the last-write time both change.
void TestTagChangesAfterRewrite() {
	TestFiles files;
	const std::filesystem::path path = files.Make("tag");
	WriteBytes(path, PatternBytes(300));
	FileSource source(path);
	SIM_EXPECT(source.Open() == ResultStatus::ok);
	const uint32 before = source.Tag();
	WriteBytes(path, std::vector<uint8>(300, uint8{0x5A}));
	std::filesystem::last_write_time(path, std::filesystem::last_write_time(path) + std::chrono::hours(1));
	const uint32 after = source.Tag();
	SIM_EXPECT(before != after);
	SIM_EXPECT(after == source.Tag());
}


// The CRC-32 of a file is the CRC-32 of its bytes, and the CRC-32 of "123456789" is the check value of CRC-32/ISO-HDLC.
void TestCrc32MatchesIsoHdlc() {
	TestFiles files;
	const std::filesystem::path path = files.Make("crc");
	const std::vector<uint8> bytes = PatternBytes(10000);
	WriteBytes(path, bytes);
	FileSource source(path);
	SIM_EXPECT(source.Open() == ResultStatus::ok);
	SIM_EXPECT(source.Crc32().IsOk());
	SIM_EXPECT(source.Crc32().Value() == static_cast<uint32>(Checksum::Crc32IsoHdlc::Calculate(std::span<const uint8>(bytes))));
	SIM_EXPECT(source.Crc32().Value() == source.Crc32().Value());

	const std::string check = "123456789";
	const std::filesystem::path checkPath = files.Make("crc-check");
	WriteBytes(checkPath, std::vector<uint8>(check.begin(), check.end()));
	FileSource checkSource(checkPath);
	SIM_EXPECT(checkSource.Open() == ResultStatus::ok);
	SIM_EXPECT(checkSource.Crc32().IsOk());
	SIM_EXPECT(checkSource.Crc32().Value() == 0xCBF43926U);
}


// A missing file: Open gives an error, and the source reads nothing.
void TestMissingFileIsAnError() {
	TestFiles files;
	const std::filesystem::path path = files.Make("missing");
	std::filesystem::remove(path);
	FileSource source(path);
	SIM_EXPECT(source.Open() == ResultStatus::notFound);
	SIM_EXPECT(source.Status() == ResultStatus::notFound);
	std::array<uint8, 4> buffer{};
	SIM_EXPECT(source.Read(0, std::span<uint8>(buffer)) == ResultStatus::notAvailable);
	SIM_EXPECT(source.Crc32().IsErr());
}


// A read past the end is outOfRange, a read inside the file is ok, and a file that shrinks after Open gives a short read, which is ioError.
void TestReadPastEndAndShortRead() {
	TestFiles files;
	const std::filesystem::path path = files.Make("reads");
	WriteBytes(path, PatternBytes(100));
	FileSource source(path);
	SIM_EXPECT(source.Open() == ResultStatus::ok);
	std::array<uint8, 20> buffer{};
	SIM_EXPECT(source.Read(90, std::span<uint8>(buffer)) == ResultStatus::outOfRange);
	SIM_EXPECT(source.Read(101, std::span<uint8>(buffer.data(), 0)) == ResultStatus::outOfRange);
	SIM_EXPECT(source.Read(80, std::span<uint8>(buffer)) == ResultStatus::ok);
	SIM_EXPECT(buffer[0] == ModelByte(80));
	std::filesystem::resize_file(path, 40);
	std::array<uint8, 100> whole{};
	SIM_EXPECT(source.Read(0, std::span<uint8>(whole)) == ResultStatus::ioError);
}


// A path in a directory that does not exist: Open gives an error, and a write gives notAvailable.
void TestWriteIntoMissingDirectoryIsAnError() {
	const std::filesystem::path directory = std::filesystem::temp_directory_path() / "vub-file-transfer-no-such-directory";
	std::error_code error;
	std::filesystem::remove_all(directory, error);
	const std::filesystem::path path = directory / "sink.bin";
	FileSink sink(path);
	SIM_EXPECT(sink.Open() == ResultStatus::notFound);
	SIM_EXPECT(sink.Status() == ResultStatus::notFound);
	std::array<uint8, 4> bytes{};
	SIM_EXPECT(sink.Write(0, std::span<const uint8>(bytes)) == ResultStatus::notAvailable);
	SIM_EXPECT(!std::filesystem::exists(directory));
}


int main() {
	TestDownloadFileIntoFile();
	TestDownloadFileWithCrc();
	TestUploadFileFromFile();
	TestUploadFileWithCrc();
	TestDownloadTableResponderBitwiseRequester();
	TestDownloadBitwiseResponderTableRequester();
	TestUploadTableRequesterBitwiseResponder();
	TestUploadBitwiseRequesterTableResponder();
	TestTableOnBothEnds();
	TestDownloadSlicingResponderTableRequester();
	TestUploadSlicingRequesterTableResponder();
	TestDownloadBitwiseResponderSlicingRequester();
	TestUploadSlicingRequesterBitwiseResponder();
	TestSlicingOnBothEnds();
	TestSinkOpenKeepsBytes();
	TestSinkOkTruncatesToSize();
	TestTagChangesAfterRewrite();
	TestCrc32MatchesIsoHdlc();
	TestMissingFileIsAnError();
	TestReadPastEndAndShortRead();
	TestWriteIntoMissingDirectoryIsAnError();
	return SimFinish("TestVubFileTransfer");
}
