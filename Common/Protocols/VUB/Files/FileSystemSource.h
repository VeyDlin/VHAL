#pragma once
#include <Protocols/VUB/Requests/Transfer.h>
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/Contract/FileSystemTypes.h>
#include <Utilities/FileSystem/Contract/IFileSystem.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>
#include <string_view>


namespace VUB {


// A file of an IFileSystem as the data of a download (ISource). Open stats the path, refuses a directory and a file of 4 GiB or more (the
// size of an ISource is 32 bits), and opens the file read-only. Read copies the bytes at an offset: it seeks only when the offset is not the
// position the source keeps, so the reads in order never seek. A backward read seeks, and a FAT module walks the cluster chain from the
// first cluster to reach the offset, so a backward read costs time in proportion to the file's position.
//
// The size is the size Stat reported at Open. A read that leaves the size, or that comes up short because the file shrank, is outOfRange,
// as MemorySource answers a range it cannot serve. A module's error is passed on, except busy: the transfer would ask for the same part
// again, so busy ends the transfer as deviceOrResourceBusy. A read on a source that is not open is notAvailable.
//
// Tag folds the modified time into the size: the size XOR the packed time (PackModifiedTime), so a rewritten file gets a new tag. With no
// modified time the tag is the size. Crc32 is the default, notSupported: the sender computes the CRC as it sends.
class FileSystemSource : public ISource {
private:
	IFileSystem& fileSystem;
	FileHandle handle{};
	bool isOpen = false;
	uint32 size = 0;
	bool hasModifiedTime = false;
	uint32 modifiedTime = 0;
	bool positionKnown = false;
	uint32 position = 0;


public:
	explicit FileSystemSource(IFileSystem& fileSystemToRead) :
		fileSystem(fileSystemToRead)
	{
	}


	FileSystemSource(const FileSystemSource&) = delete;
	FileSystemSource& operator=(const FileSystemSource&) = delete;


	~FileSystemSource() {
		Close();
	}


	// Packs a modified time into 32 bits, in the DOS format of FAT: the year from 1980 in 7 bits (1980 to 2107), the month in 4 bits, the day
	// in 5 bits, the hour in 5 bits, the minute in 6 bits, and the second divided by 2 in 5 bits, from the most significant bit down.
	// A year before 1980 is 1980, and a year after 2107 is 2107.
	static uint32 PackModifiedTime(const FileTime& time) {
		uint32 year = time.year >= 1980 ? static_cast<uint32>(time.year - 1980) : 0u;
		if (year > 127u) {
			year = 127u;
		}

		const uint32 month = static_cast<uint32>(time.month) & 0x0Fu;
		const uint32 day = static_cast<uint32>(time.day) & 0x1Fu;
		const uint32 hour = static_cast<uint32>(time.hour) & 0x1Fu;
		const uint32 minute = static_cast<uint32>(time.minute) & 0x3Fu;
		const uint32 twoSeconds = (static_cast<uint32>(time.second) / 2u) & 0x1Fu;
		return (year << 25) | (month << 21) | (day << 16) | (hour << 11) | (minute << 5) | twoSeconds;
	}


	// Opens the file at path. It closes the file the source had open before, so a failed Open leaves the source closed.
	ResultStatus Open(std::string_view path) {
		Close();
		FileStat stat;
		ResultStatus status = fileSystem.Stat(path, stat);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (stat.isDirectory) {
			return ResultStatus::isDirectory;
		}

		if (stat.size >= 0x100000000ull) {
			return ResultStatus::outOfRange;
		}

		FileHandle opened{};
		status = fileSystem.Open(path, OpenMode::read, opened);
		if (status != ResultStatus::ok) {
			return status;
		}

		handle = opened;
		isOpen = true;
		size = static_cast<uint32>(stat.size);
		hasModifiedTime = stat.hasModifiedTime;
		modifiedTime = hasModifiedTime ? PackModifiedTime(stat.modified) : 0u;
		positionKnown = true;
		position = 0;
		return ResultStatus::ok;
	}


	// Closes the file. A closed source has no size, and its reads are notAvailable.
	void Close() {
		if (!isOpen) {
			return;
		}

		fileSystem.Close(handle);
		handle = FileHandle{};
		isOpen = false;
		size = 0;
		hasModifiedTime = false;
		modifiedTime = 0;
		positionKnown = false;
		position = 0;
	}


	uint32 Size() const override {
		return size;
	}


	uint32 Tag() const override {
		if (!hasModifiedTime) {
			return size;
		}

		return size ^ modifiedTime;
	}


	ResultStatus Read(uint32 offset, std::span<uint8> bytes) override {
		if (!isOpen) {
			return ResultStatus::notAvailable;
		}

		if (offset > size || bytes.size() > static_cast<std::size_t>(size - offset)) {
			return ResultStatus::outOfRange;
		}

		if (!positionKnown || offset != position) {
			positionKnown = false;
			uint64 reached = 0;
			ResultStatus seek = fileSystem.Seek(handle, static_cast<int64>(offset), SeekOrigin::begin, reached);
			if (seek != ResultStatus::ok) {
				return NotBusy(seek);
			}

			position = offset;
			positionKnown = true;
		}

		std::size_t total = 0;
		while (total < bytes.size()) {
			std::size_t count = 0;
			ResultStatus status = fileSystem.Read(handle, bytes.subspan(total), count);
			if (status != ResultStatus::ok) {
				positionKnown = false;
				return NotBusy(status);
			}

			if (count == 0) {
				positionKnown = false;
				return ResultStatus::outOfRange;
			}

			total += count;
		}

		position = offset + static_cast<uint32>(bytes.size());
		return ResultStatus::ok;
	}


private:
	// A busy answer from the module would make the transfer ask for the same part again, so it ends the transfer instead.
	static ResultStatus NotBusy(ResultStatus status) {
		if (status == ResultStatus::busy) {
			return ResultStatus::deviceOrResourceBusy;
		}

		return status;
	}
};


}
