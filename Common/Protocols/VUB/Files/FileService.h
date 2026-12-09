#pragma once
#include <Protocols/VUB/Files/DirectorySource.h>
#include <Protocols/VUB/Files/FileCommands.h>
#include <Protocols/VUB/Files/FileSystemSource.h>
#include <Protocols/VUB/Requests/ReadAheadSource.h>
#include <Protocols/VUB/Requests/Ticket.h>
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/Contract/IFileSystem.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>


// A device's file service: a list command that sends the listing of a directory, and a get command that sends a file, both of an IFileSystem.
// The application declares the two commands with a FilePathBody request and a FileStatus reply, Download() and the reply timeouts it chooses,
// and its handlers call OnList and OnGet. See .wiki/Common/Protocols/VUB/Files/FileService.md for the declaration and the statuses.
//
// The service holds one source of each command, so a command runs one transfer at a time: a request of a command whose transfer is still open
// is answered busy. The volume is set with SetFileSystem; nullptr means no volume, and both commands then answer noVolume.


namespace VUB {


template<typename Commands, auto ListCommand, auto GetCommand, std::size_t NameBytes = 256, std::size_t PathBytes = FilePathBytes>
class FileService {
public:
	using ListTicket = VUB::Ticket<Commands, ListCommand>;
	using GetTicket = VUB::Ticket<Commands, GetCommand>;


private:
	using ListingSource = DirectorySource<static_cast<uint32>(NameBytes), static_cast<uint32>(PathBytes)>;


	IFileSystem* fileSystem = nullptr;
	// The sources are optional because a source holds a reference to its module, so it is built when the first request needs it. A source
	// stays where it is built while its transfer runs, so a source is closed on a volume change, and never destroyed under a transfer.
	std::optional<ListingSource> listing;
	std::optional<FileSystemSource> file;
	// The stage of the get's reads, and the read-ahead source over the file that a get builds over it. The read-ahead source is built with
	// each get, while no get runs, so a get starts with an empty stage.
	std::span<uint8> fileStage;
	std::optional<ReadAheadSource> readAhead;
	ListTicket activeList;
	GetTicket activeGet;


public:
	// The stage is the buffer that the file's reads are staged in, the caller's to place (for example in DMA-capable memory). An empty stage reads
	// the file directly.
	explicit FileService(std::span<uint8> readStage = std::span<uint8>()) :
		fileStage(readStage)
	{
	}


	FileService(const FileService&) = delete;
	FileService& operator=(const FileService&) = delete;


	// Sets the volume the commands read. nullptr means no volume. A change closes the open sources: a transfer that runs on one then ends with
	// the source's read error (notAvailable). The module that was set before must still be alive when this is called, since the sources close
	// on it.
	void SetFileSystem(IFileSystem* fileSystemToServe) {
		if (listing.has_value()) {
			listing->Close();
		}

		if (file.has_value()) {
			file->Close();
		}

		// The stage holds the bytes of the file that is closed, so it is dropped: a read after the change asks the closed file, and fails.
		if (readAhead.has_value()) {
			readAhead->Invalidate();
		}

		fileSystem = fileSystemToServe;
	}


	// The list command. Opens the directory at the path, and sends its listing as the transfer of the ticket; the final is done. An open that
	// fails is the final of its FileStatus (see Files/FileService.md).
	void OnList(ListTicket ticket, const FilePathBody& body) {
		if (activeList.Open()) {
			static_cast<void>(ticket.Finish(FileStatus::busy));
			return;
		}

		if (fileSystem == nullptr) {
			static_cast<void>(ticket.Finish(FileStatus::noVolume));
			return;
		}

		if (!IsUsablePath(body)) {
			static_cast<void>(ticket.Finish(FileStatus::badPath));
			return;
		}

		listing.emplace(*fileSystem);
		ResultStatus opened = listing->Open(FilePathView(body));
		if (opened != ResultStatus::ok) {
			static_cast<void>(ticket.Finish(MapOpenStatus(opened)));
			return;
		}

		activeList = ticket;
		ResultStatus sent = ticket.Send(*listing, FileStatus::done);
		if (sent != ResultStatus::ok) {
			activeList = ListTicket{};
			static_cast<void>(ticket.Finish(MapSendStatus(sent)));
		}
	}


	// The get command. Opens the file at the path, and sends its bytes as the transfer of the ticket; the final is done. An open that fails is the
	// final of its FileStatus (see Files/FileService.md).
	void OnGet(GetTicket ticket, const FilePathBody& body) {
		if (activeGet.Open()) {
			static_cast<void>(ticket.Finish(FileStatus::busy));
			return;
		}

		if (fileSystem == nullptr) {
			static_cast<void>(ticket.Finish(FileStatus::noVolume));
			return;
		}

		if (!IsUsablePath(body)) {
			static_cast<void>(ticket.Finish(FileStatus::badPath));
			return;
		}

		file.emplace(*fileSystem);
		ResultStatus opened = file->Open(FilePathView(body));
		if (opened != ResultStatus::ok) {
			static_cast<void>(ticket.Finish(MapOpenStatus(opened)));
			return;
		}

		ISource* source = &*file;
		if (!fileStage.empty()) {
			readAhead.emplace(*file, fileStage);
			source = &*readAhead;
		}

		activeGet = ticket;
		ResultStatus sent = ticket.Send(*source, FileStatus::done);
		if (sent != ResultStatus::ok) {
			activeGet = GetTicket{};
			static_cast<void>(ticket.Finish(MapSendStatus(sent)));
		}
	}


private:
	// A path is usable when it is not empty and has no NUL byte. Its UTF-8 is not checked.
	static bool IsUsablePath(const FilePathBody& body) {
		const std::string_view path = FilePathView(body);
		return !path.empty() && path.find('\0') == std::string_view::npos;
	}


	// The FileStatus of a source's open error. See the table in Files/FileService.md.
	static FileStatus MapOpenStatus(ResultStatus status) {
		switch (status) {
			case ResultStatus::notFound:
			case ResultStatus::noSuchFileOrDirectory:
			case ResultStatus::fileNotExists:
			case ResultStatus::notExist:
				return FileStatus::notFound;
			case ResultStatus::notDirectory:
				return FileStatus::notDirectory;
			case ResultStatus::isDirectory:
				return FileStatus::isDirectory;
			case ResultStatus::outOfRange:
			case ResultStatus::fileTooLarge:
				return FileStatus::tooLarge;
			case ResultStatus::busy:
			case ResultStatus::deviceOrResourceBusy:
			case ResultStatus::textFileBusy:
			case ResultStatus::resourceLocked:
				return FileStatus::busy;
			case ResultStatus::notReady:
			case ResultStatus::noInit:
			case ResultStatus::noDetected:
			case ResultStatus::notAvailable:
			case ResultStatus::noSuchDevice:
			case ResultStatus::noSuchDeviceOrAddress:
				return FileStatus::noVolume;
			case ResultStatus::invalidParameter:
			case ResultStatus::invalidArgument:
			case ResultStatus::fileNameTooLong:
				return FileStatus::badPath;
			default:
				return FileStatus::ioError;
		}
	}


	// The FileStatus of a Send that the layer refused: busy when the layer's transfers are all in use, tooLarge for a source over the layer's
	// largest transfer, and ioError for anything else.
	static FileStatus MapSendStatus(ResultStatus status) {
		switch (status) {
			case ResultStatus::busy:
			case ResultStatus::deviceOrResourceBusy:
				return FileStatus::busy;
			case ResultStatus::invalidParameter:
				return FileStatus::tooLarge;
			default:
				return FileStatus::ioError;
		}
	}
};


}
