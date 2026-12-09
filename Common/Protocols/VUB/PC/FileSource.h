#pragma once
#include <Protocols/VUB/Requests/Transfer.h>
#include <Utilities/Checksum/CRC/Engine/CrcTable.h>
#include <Utilities/Checksum/CRC/Preset/Crc32IsoHdlc.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <span>
#include <utility>


namespace VUB::PC {


// A file as the data of an upload or a download (ISource), on the PC. Open opens the file and reads its size. A file over 4 GiB, the largest
// size an offset holds, and a file that cannot be opened give an error: Open returns it and Status gives it later. The source then reads
// nothing, and Read returns notAvailable.
//
// Read seeks to the offset and reads the bytes. A read past the end is outOfRange, and a read that comes up short (the file shrank after
// Open) is ioError.
//
// Tag folds the file's current size and last-write time into 32 bits: the size, XOR the low 32 bits of the time, XOR the high 32 bits. A
// rewritten file changes its time, so it gets a new tag, and a resumed download compares the tag it had with this one.
//
// Crc32 is the CRC-32 (Checksum::Crc32IsoHdlc, with the table engine) of the whole file. It is computed from the file the first time it is asked, and kept, so
// a later change to the file is not seen by the same source.
class FileSource : public ISource {
public:
	// The largest file: its size must fit the 32-bit offsets of the transfer.
	static constexpr std::uintmax_t maxBytes = 0xFFFFFFFFu;


private:
	std::filesystem::path path;
	std::ifstream stream;
	ResultStatus status = ResultStatus::noInit;
	uint32 size = 0;
	mutable bool crcKnown = false;
	mutable Result<uint32> crc = ResultStatus::notSupported;


public:
	explicit FileSource(std::filesystem::path path) :
		path(std::move(path))
	{
	}


	// Opens the file and reads its size. Returns ok when the source can be read; an error otherwise, and then the source stays unusable.
	ResultStatus Open() {
		std::error_code error;
		const std::uintmax_t bytes = std::filesystem::file_size(path, error);
		if (error) {
			status = std::filesystem::exists(path, error) ? ResultStatus::ioError : ResultStatus::notFound;
			return status;
		}

		if (bytes > maxBytes) {
			status = ResultStatus::outOfRange;
			return status;
		}

		stream.open(path, std::ios::in | std::ios::binary);
		if (!stream.is_open()) {
			status = ResultStatus::ioError;
			return status;
		}

		size = static_cast<uint32>(bytes);
		status = ResultStatus::ok;
		return status;
	}


	// The result of Open: ok when the source can be read.
	ResultStatus Status() const {
		return status;
	}


	uint32 Size() const override {
		return size;
	}


	uint32 Tag() const override {
		std::error_code timeError;
		const std::filesystem::file_time_type time = std::filesystem::last_write_time(path, timeError);
		std::error_code sizeError;
		const std::uintmax_t bytes = std::filesystem::file_size(path, sizeError);
		if (timeError || sizeError) {
			return 0;
		}

		const uint64 ticks = static_cast<uint64>(time.time_since_epoch().count());
		return static_cast<uint32>(bytes) ^ static_cast<uint32>(ticks) ^ static_cast<uint32>(ticks >> 32);
	}


	ResultStatus Read(uint32 offset, std::span<uint8> bytes) override {
		if (status != ResultStatus::ok) {
			return ResultStatus::notAvailable;
		}

		if (offset > size || bytes.size() > static_cast<std::size_t>(size - offset)) {
			return ResultStatus::outOfRange;
		}

		stream.clear();
		stream.seekg(static_cast<std::streamoff>(offset));
		stream.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
		if (stream.gcount() != static_cast<std::streamsize>(bytes.size())) {
			return ResultStatus::ioError;
		}

		return ResultStatus::ok;
	}


	Result<uint32> Crc32() const override {
		if (!crcKnown) {
			crc = ComputeCrc();
			crcKnown = true;
		}

		return crc;
	}


private:
	// The CRC-32 of the file, read in chunks: the file is not held in memory.
	Result<uint32> ComputeCrc() const {
		if (status != ResultStatus::ok) {
			return ResultStatus::notAvailable;
		}

		std::ifstream reader(path, std::ios::in | std::ios::binary);
		if (!reader.is_open()) {
			return ResultStatus::ioError;
		}

		Checksum::Crc32IsoHdlc::With<Checksum::CrcTable> running;
		std::array<uint8, 4096> chunk{};
		uint32 left = size;
		while (left > 0) {
			const std::size_t length = left < chunk.size() ? static_cast<std::size_t>(left) : chunk.size();
			reader.read(reinterpret_cast<char*>(chunk.data()), static_cast<std::streamsize>(length));
			if (reader.gcount() != static_cast<std::streamsize>(length)) {
				return ResultStatus::ioError;
			}

			running.Add(std::span<const uint8>(chunk.data(), length));
			left -= static_cast<uint32>(length);
		}

		return running.Get();
	}
};


}
