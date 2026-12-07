#pragma once
#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Utilities/FileSystem/Contract/FileSystemTypes.h>
#include <Utilities/FileSystem/Volume/VolumeType.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>
#include <string_view>


// One file system module, behind the one contract an application uses. A module is chosen at run time by its Mount, so the
// interface is virtual; the object of a module is its state, with every buffer a template parameter and no heap.
//
// Every call is thread context only, as IBlockDevice is. A call on a mounted volume whose medium is not present returns notReady,
// and the handles of the volume turn stale: they answer badFileNumber. The application unmounts and remounts; no call remounts
// by itself.
//
// A path is UTF-8 with '/' separators and is valid for the call only. A module may copy it into its own fixed buffer when the
// path must outlive the call. Read and Write take the caller's span; the module never returns a pointer into its own state.
class IFileSystem {
public:
	// Mounts the volume. ok, notRecognized when the volume is not this module's file system, readOnly when the medium is
	// protected and the module cannot mount it even read-only, or the device's error. Every other call is valid after ok.
	virtual ResultStatus Mount(IBlockDevice& volume, MountOptions options) = 0;


	// Flushes the open files and writes, and lets the device go. ok, or noInit when the module is not mounted.
	virtual ResultStatus Unmount() = 0;


	// The file system that Mount recognized.
	virtual FileSystemType Type() const = 0;


	// Opens a file. A missing file without create is noSuchFileOrDirectory; with create it is made. truncate empties the file
	// before the open returns. A missing parent is noSuchFileOrDirectory, and a path that names a directory is isDirectory.
	virtual ResultStatus Open(std::string_view path, OpenMode mode, FileHandle& handle) = 0;


	// Reads from the position. A short read means the end of the file; bytesRead is 0 at the end. A handle of a closed file is
	// badFileNumber.
	virtual ResultStatus Read(FileHandle handle, std::span<uint8> data, std::size_t& bytesRead) = 0;


	// Writes at the position. A full volume is noSpaceLeftOnDevice; the bytes before the error are counted in bytesWritten. A
	// write on a read-only mount is readOnly.
	virtual ResultStatus Write(FileHandle handle, std::span<const uint8> data, std::size_t& bytesWritten) = 0;


	// Moves the position. The origin is the beginning, the current position or the end of the file. A position past the end is
	// allowed and reads as the end; a negative position is outOfRange.
	virtual ResultStatus Seek(FileHandle handle, int64 offset, SeekOrigin origin, uint64& position) = 0;


	// Flushes the file and closes it. A handle of a closed file is badFileNumber.
	virtual ResultStatus Close(FileHandle handle) = 0;


	// Makes the writes of the file durable. ok, or badFileNumber.
	virtual ResultStatus Sync(FileHandle handle) = 0;


	// Reports a path without opening it.
	virtual ResultStatus Stat(std::string_view path, FileStat& stat) = 0;


	// Opens a directory for listing. A path that names a file is notDirectory.
	virtual ResultStatus OpenDirectory(std::string_view path, DirectoryHandle& handle) = 0;


	// Copies the next entry's name into name and reports the entry. notFound at the end of the directory, and badFileNumber for
	// a closed handle. The name is cut to name.size() - 1 bytes and NUL-terminated; nameTruncated says the full name did not
	// fit. A zero-length span copies nothing and reports truncation when the name is not empty.
	virtual ResultStatus ReadDirectory(DirectoryHandle handle, DirectoryEntry& entry, std::span<char> name) = 0;


	// Closes a directory handle. A closed handle is badFileNumber.
	virtual ResultStatus CloseDirectory(DirectoryHandle handle) = 0;


	// Renames a file or a directory. A missing source is noSuchFileOrDirectory; an existing target is fileExists. A directory
	// can only be renamed within its parent in the first version.
	virtual ResultStatus Rename(std::string_view from, std::string_view to) = 0;


	// Removes a file, or an empty directory. A directory with entries is directoryNotEmpty; a read-only mount is readOnly.
	virtual ResultStatus Remove(std::string_view path) = 0;


	// Creates a directory. A missing parent is noSuchFileOrDirectory; an existing path is fileExists.
	virtual ResultStatus MakeDirectory(std::string_view path) = 0;


	// Removes an empty directory. A directory with entries is directoryNotEmpty.
	virtual ResultStatus RemoveDirectory(std::string_view path) = 0;


protected:
	// Not deleted through the base: the destructor is protected and non-virtual, so no deleting destructor (and no heap free) is linked
	// into a program that never deletes a file system through its base.
	~IFileSystem() = default;
};
