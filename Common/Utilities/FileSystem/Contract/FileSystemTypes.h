#pragma once
#include <Utilities/DataTypes.h>
#include <cstddef>


// The value of FileHandle::index and DirectoryHandle::index before an open, and after a close. A table of 65535 handles or
// more cannot use it as a slot number, which is beyond the fixed tables of a module.
constexpr uint16 InvalidHandleIndex = 0xFFFF;


// The mode of an Open call, as a flag set. read alone opens an existing file for reading, write alone for writing, and every
// combination is allowed. create makes the file when it does not exist, truncate empties it, and append starts every write at
// the end. write is required for truncate and append; create with read alone creates an empty file opened for reading.
enum class OpenMode : uint8 {
	read = 0x01,
	write = 0x02,
	create = 0x04,
	truncate = 0x08,
	append = 0x10,
};


constexpr OpenMode operator|(OpenMode left, OpenMode right) {
	return static_cast<OpenMode>(static_cast<uint8>(left) | static_cast<uint8>(right));
}


// Whether every flag of flag is set in mode.
constexpr bool HasMode(OpenMode mode, OpenMode flag) {
	return (static_cast<uint8>(mode) & static_cast<uint8>(flag)) == static_cast<uint8>(flag);
}


// An open file. index names the slot in the module's open-file table, and generation tells a handle of a closed file from the
// handle of the next file that takes the slot.
struct FileHandle {
	uint16 index = InvalidHandleIndex;
	uint16 generation = 0;
};


// An open directory, with the same slot and generation rule as FileHandle.
struct DirectoryHandle {
	uint16 index = InvalidHandleIndex;
	uint16 generation = 0;
};


// Where a Seek starts: the beginning of the file, the current position, or the end.
enum class SeekOrigin : uint8 {
	begin,
	current,
	end,
};


// A moment of a file's modification time. The fields are the ones a module can supply; hasModifiedTime of FileStat says
// whether they are meaningful.
struct FileTime {
	uint16 year = 0;
	uint8 month = 0;
	uint8 day = 0;
	uint8 hour = 0;
	uint8 minute = 0;
	uint8 second = 0;
};


// What Stat reports about a path.
struct FileStat {
	bool isDirectory = false;
	bool hasModifiedTime = false;
	uint64 size = 0;
	uint32 attributes = 0;
	FileTime modified{};
};


// One entry of a directory listing. nameLength is the length of the whole name in bytes, and nameTruncated says that the name
// did not fit the caller's span and only its prefix was copied.
struct DirectoryEntry {
	bool isDirectory = false;
	bool hasModifiedTime = false;
	bool nameTruncated = false;
	uint64 size = 0;
	uint32 attributes = 0;
	uint32 nameLength = 0;
	FileTime modified{};
};


// The options of a mount. readOnly mounts a writable medium without writing to it; a medium that reports readOnly is mounted
// read-only whatever the option says.
struct MountOptions {
	bool readOnly = false;
};
