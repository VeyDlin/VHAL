#pragma once
#include <Protocols/VUB/Bytes.h>
#include <Protocols/VUB/Files/FileSystemSource.h>
#include <Protocols/VUB/Requests/Transfer.h>
#include <Utilities/Checksum/CRC/Engine/CrcTable.h>
#include <Utilities/Checksum/CRC/Preset/Crc32IsoHdlc.h>
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/Contract/FileSystemTypes.h>
#include <Utilities/FileSystem/Contract/IFileSystem.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <string_view>


namespace VUB {


// The listing of one directory as the data of a download (ISource). The data is the entries back to back, with no header, each entry:
//
//   flags(1)  bit 0 directory, bit 1 name truncated, bit 2 has modified time, the other bits 0
//   size(4)   uint32, little-endian; a size of 4 GiB or more is 0xFFFFFFFF
//   time(4)   the packed modified time of FileSystemSource::PackModifiedTime, little-endian; 0 without a time
//   length(2) the length of the name bytes that follow, little-endian
//   name      UTF-8 bytes
//
// NameBytes bounds the name: a longer name is cut to NameBytes bytes and gets the truncated flag. PathBytes bounds the path, which the source
// keeps to reopen the directory. The "." and ".." entries are skipped.
//
// Open walks the directory once: the total size and the CRC-32 of the listing (Checksum::Crc32IsoHdlc, table engine) are computed then, so
// Size, Crc32 and Tag (the CRC) are known before the transfer. The listing is not held: Read keeps a cursor with the directory handle, the
// current entry's bytes, and the offset where it starts. A read at or after the cursor walks on from it; a read before the cursor reopens
// the directory and walks from the start. A read is one entry at a time, so the source holds one entry's bytes, not the listing.
//
// If the directory changes after Open, the bytes of the listing differ from the size and the CRC that Open computed, and the receiver's
// check of the CRC-32 fails the transfer. The source does not detect the change.
//
// Read gives notAvailable on a source that is not open, outOfRange past the size or when the directory ends sooner than Open found, and
// passes on a module's error, except busy, which ends the transfer as deviceOrResourceBusy (see FileSystemSource).
template<uint32 NameBytes, uint32 PathBytes = 128>
class DirectorySource : public ISource {
public:
	static_assert(NameBytes <= 0xFFFFu, "A name length is 2 bytes");


private:
	static constexpr uint32 EntryHeaderBytes = 11;
	static constexpr uint8 FlagDirectory = 0x01;
	static constexpr uint8 FlagTruncated = 0x02;
	static constexpr uint8 FlagHasTime = 0x04;


	IFileSystem& fileSystem;
	std::array<char, PathBytes> path{};
	uint32 pathLength = 0;
	DirectoryHandle handle{};
	bool handleOpen = false;
	uint32 size = 0;
	uint32 checksum = 0;
	uint32 cursorStart = 0;
	uint32 cursorLength = 0;
	bool cursorValid = false;
	std::array<uint8, EntryHeaderBytes + NameBytes> entry{};


public:
	explicit DirectorySource(IFileSystem& fileSystemToList) :
		fileSystem(fileSystemToList)
	{
	}


	DirectorySource(const DirectorySource&) = delete;
	DirectorySource& operator=(const DirectorySource&) = delete;


	~DirectorySource() {
		Close();
	}


	// Opens the directory at directoryPath, and walks it once for the size and the CRC-32. It closes the directory the source had open before.
	// A path too long for PathBytes is invalidParameter; a path that names a file is notDirectory.
	ResultStatus Open(std::string_view directoryPath) {
		Close();
		if (directoryPath.size() > PathBytes) {
			return ResultStatus::invalidParameter;
		}

		std::copy(directoryPath.begin(), directoryPath.end(), path.begin());
		pathLength = static_cast<uint32>(directoryPath.size());
		ResultStatus status = Rewind();
		if (status != ResultStatus::ok) {
			return status;
		}

		Checksum::Crc32IsoHdlc::With<Checksum::CrcTable> running;
		uint32 total = 0;
		for (;;) {
			status = LoadNext();
			if (status == ResultStatus::notFound) {
				break;
			}

			if (status != ResultStatus::ok) {
				Close();
				return NotBusy(status);
			}

			if (cursorLength > 0xFFFFFFFFu - total) {
				Close();
				return ResultStatus::outOfRange;
			}

			running.Add(std::span<const uint8>(entry.data(), cursorLength));
			total += cursorLength;
			cursorStart += cursorLength;
			cursorLength = 0;
		}

		size = total;
		checksum = running.Get();
		status = Rewind();
		if (status != ResultStatus::ok) {
			Close();
			return status;
		}

		return ResultStatus::ok;
	}


	// Closes the directory handle. A closed source has no size and no CRC.
	void Close() {
		if (handleOpen) {
			fileSystem.CloseDirectory(handle);
			handleOpen = false;
		}

		size = 0;
		checksum = 0;
		cursorStart = 0;
		cursorLength = 0;
		cursorValid = false;
	}


	uint32 Size() const override {
		return size;
	}


	// The CRC-32 of the listing, which Open computed; it is the tag, so a changed listing has another tag.
	uint32 Tag() const override {
		return checksum;
	}


	Result<uint32> Crc32() const override {
		if (!handleOpen) {
			return ResultStatus::notAvailable;
		}

		return checksum;
	}


	ResultStatus Read(uint32 offset, std::span<uint8> bytes) override {
		if (!handleOpen) {
			return ResultStatus::notAvailable;
		}

		if (offset > size || bytes.size() > static_cast<std::size_t>(size - offset)) {
			return ResultStatus::outOfRange;
		}

		if (!cursorValid || offset < cursorStart) {
			ResultStatus status = Rewind();
			if (status != ResultStatus::ok) {
				return NotBusy(status);
			}
		}

		std::size_t copied = 0;
		while (copied < bytes.size()) {
			const uint32 at = offset + static_cast<uint32>(copied);
			while (at >= cursorStart + cursorLength) {
				cursorStart += cursorLength;
				cursorLength = 0;
				ResultStatus status = LoadNext();
				if (status == ResultStatus::notFound) {
					return ResultStatus::outOfRange;
				}

				if (status != ResultStatus::ok) {
					cursorValid = false;
					return NotBusy(status);
				}
			}

			const uint32 inside = at - cursorStart;
			const std::size_t available = static_cast<std::size_t>(cursorLength - inside);
			const std::size_t wanted = bytes.size() - copied;
			const std::size_t length = available < wanted ? available : wanted;
			for (std::size_t index = 0; index < length; index++) {
				bytes[copied + index] = entry[inside + index];
			}

			copied += length;
		}

		return ResultStatus::ok;
	}


private:
	// The module's busy would make the transfer ask for the same part again, so it ends the transfer instead.
	static ResultStatus NotBusy(ResultStatus status) {
		if (status == ResultStatus::busy) {
			return ResultStatus::deviceOrResourceBusy;
		}

		return status;
	}


	// Whether the name of nameLength bytes is "." or "..".
	static bool IsDotName(const std::array<char, NameBytes + 1>& name, std::size_t nameLength) {
		if (nameLength == 1) {
			return name[0] == '.';
		}

		return nameLength == 2 && name[0] == '.' && name[1] == '.';
	}


	// Closes the directory handle if it is open, and opens the path again at the start of the listing.
	ResultStatus Rewind() {
		if (handleOpen) {
			fileSystem.CloseDirectory(handle);
			handleOpen = false;
		}

		cursorStart = 0;
		cursorLength = 0;
		cursorValid = false;
		ResultStatus status = fileSystem.OpenDirectory(std::string_view(path.data(), pathLength), handle);
		if (status != ResultStatus::ok) {
			return status;
		}

		handleOpen = true;
		cursorValid = true;
		return ResultStatus::ok;
	}


	// Reads the next listed entry that is not "." or "..", and encodes it into entry. The cursor's length is set to its encoded length. The
	// module's notFound is the end of the directory, and it is returned as it is.
	ResultStatus LoadNext() {
		for (;;) {
			DirectoryEntry listed{};
			std::array<char, NameBytes + 1> name{};
			ResultStatus status = fileSystem.ReadDirectory(handle, listed, std::span<char>(name));
			if (status != ResultStatus::ok) {
				return status;
			}

			const bool cut = listed.nameTruncated || listed.nameLength > NameBytes;
			const std::size_t nameCopied = cut ? static_cast<std::size_t>(NameBytes) : static_cast<std::size_t>(listed.nameLength);
			if (!cut && IsDotName(name, nameCopied)) {
				continue;
			}

			uint8 flags = 0;
			if (listed.isDirectory) {
				flags = static_cast<uint8>(flags | FlagDirectory);
			}

			if (cut) {
				flags = static_cast<uint8>(flags | FlagTruncated);
			}

			if (listed.hasModifiedTime) {
				flags = static_cast<uint8>(flags | FlagHasTime);
			}

			const uint32 sizeField = listed.size >= 0x100000000ull ? 0xFFFFFFFFu : static_cast<uint32>(listed.size);
			const uint32 timeField = listed.hasModifiedTime ? FileSystemSource::PackModifiedTime(listed.modified) : 0u;
			entry[0] = flags;
			PutLe32(entry.data() + 1, sizeField);
			PutLe32(entry.data() + 5, timeField);
			PutLe16(entry.data() + 9, static_cast<uint16>(nameCopied));
			for (std::size_t index = 0; index < nameCopied; index++) {
				entry[EntryHeaderBytes + index] = static_cast<uint8>(name[index]);
			}

			cursorLength = EntryHeaderBytes + static_cast<uint32>(nameCopied);
			return ResultStatus::ok;
		}
	}
};


}
