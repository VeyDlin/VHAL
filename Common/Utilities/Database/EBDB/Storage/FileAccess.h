#pragma once
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/Contract/FileSystemTypes.h>
#include <Utilities/FileSystem/Contract/IFileSystem.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>
#include <string_view>


// The three things the store needs from IFileSystem beyond its calls: whether a path exists, a read of exactly a number of bytes at an
// offset, and a write of all of a buffer at the position. IFileSystem reads and writes at the position a handle keeps, so these
// wrappers seek before a read and check the count of a write.


namespace EBDB::Storage {


// Whether a path names a file. noSuchFileOrDirectory is the answer for a missing path; any other failure of Stat is passed on.
inline Result<bool> PathExists(IFileSystem& fileSystem, std::string_view path) {
	FileStat stat;
	ResultStatus status = fileSystem.Stat(path, stat);
	if (status == ResultStatus::ok) {
		return true;
	}
	if (status == ResultStatus::noSuchFileOrDirectory) {
		return false;
	}
	return status;
}


// Reads exactly buffer.size() bytes at offset. False means the file ends first, which is how a torn tail looks. Errors of the file
// system are passed on, because treating a failed read as the end would silently drop committed data.
inline Result<bool> ReadFully(IFileSystem& fileSystem, FileHandle handle, uint64 offset, std::span<uint8> buffer) {
	uint64 position = 0;
	ResultStatus status = fileSystem.Seek(handle, static_cast<int64>(offset), SeekOrigin::begin, position);
	if (status != ResultStatus::ok) {
		return status;
	}

	std::size_t total = 0;
	while (total < buffer.size()) {
		std::size_t count = 0;
		status = fileSystem.Read(handle, buffer.subspan(total), count);
		if (status != ResultStatus::ok) {
			return status;
		}
		if (count == 0) {
			return false;
		}
		total += count;
	}
	return true;
}


// Writes all of data at the position of the handle. A short write is ioError: the bytes that did reach the file are the caller's
// problem, and the store refuses further commits after any failed write.
inline ResultStatus WriteFully(IFileSystem& fileSystem, FileHandle handle, std::span<const uint8> data) {
	std::size_t written = 0;
	ResultStatus status = fileSystem.Write(handle, data, written);
	if (status != ResultStatus::ok) {
		return status;
	}
	if (written != data.size()) {
		return ResultStatus::ioError;
	}
	return ResultStatus::ok;
}


}  // namespace EBDB::Storage
