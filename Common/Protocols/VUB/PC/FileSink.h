#pragma once
#include <Protocols/VUB/Requests/Transfer.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <span>
#include <utility>


namespace VUB::PC {


// A file as the place of an upload or a download (ISink), on the PC. Open creates the file when it is missing and opens it without
// truncating it, so a resumed transfer keeps the bytes it already has. A path whose directory does not exist, or a file that cannot be
// opened, gives an error: Open returns it and Status gives it later. The sink then writes nothing, and Write and ReadBack return
// notAvailable.
//
// Write seeks to the offset and writes the bytes; the file grows when the bytes go past its end. ReadBack seeks and reads the bytes that
// were written, so the receiver can check their CRC. A short read is ioError.
//
// Finish is called once, when the transfer ends. It flushes and closes the file, and keeps the result, the size and the CRC for the
// application (FinalResult, FinalSize, FinalCrc). With ok the file is truncated to size, which removes the bytes past the end of the data.
// With an error the file is kept as it is, so the application can resume the transfer with a new FileSink on the same path.
class FileSink : public ISink {
private:
	std::filesystem::path path;
	std::fstream stream;
	ResultStatus status = ResultStatus::noInit;
	bool finished = false;
	ResultStatus finalResult = ResultStatus::notAvailable;
	uint32 finalSize = 0;
	Result<uint32> finalCrc = ResultStatus::notSupported;


public:
	explicit FileSink(std::filesystem::path path) :
		path(std::move(path))
	{
	}


	// Opens the file for writing, and creates it when it is missing. Returns ok when the sink can be written; an error otherwise.
	ResultStatus Open() {
		std::error_code error;
		if (!std::filesystem::exists(path, error)) {
			std::ofstream creator(path, std::ios::out | std::ios::binary);
			if (!creator.is_open()) {
				const bool parentMissing = path.has_parent_path() && !std::filesystem::is_directory(path.parent_path(), error);
				status = parentMissing ? ResultStatus::notFound : ResultStatus::ioError;
				return status;
			}
		}

		stream.open(path, std::ios::in | std::ios::out | std::ios::binary);
		if (!stream.is_open()) {
			status = ResultStatus::ioError;
			return status;
		}

		status = ResultStatus::ok;
		return status;
	}


	// The result of Open: ok when the sink can be written.
	ResultStatus Status() const {
		return status;
	}


	ResultStatus Write(uint32 offset, std::span<const uint8> bytes) override {
		if (status != ResultStatus::ok || finished) {
			return ResultStatus::notAvailable;
		}

		stream.clear();
		stream.seekp(static_cast<std::streamoff>(offset));
		stream.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
		return stream.good() ? ResultStatus::ok : ResultStatus::ioError;
	}


	ResultStatus ReadBack(uint32 offset, std::span<uint8> bytes) override {
		if (status != ResultStatus::ok || finished) {
			return ResultStatus::notAvailable;
		}

		stream.clear();
		stream.seekg(static_cast<std::streamoff>(offset));
		stream.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
		if (stream.gcount() != static_cast<std::streamsize>(bytes.size())) {
			return ResultStatus::ioError;
		}

		return ResultStatus::ok;
	}


	void Finish(ResultStatus result, uint32 size, Result<uint32> crc) override {
		finished = true;
		finalResult = result;
		finalSize = size;
		finalCrc = crc;
		if (status != ResultStatus::ok) {
			return;
		}

		stream.flush();
		const bool flushed = stream.good();
		stream.close();
		if (result != ResultStatus::ok) {
			return;
		}

		std::error_code error;
		if (!flushed) {
			finalResult = ResultStatus::ioError;
			return;
		}

		std::filesystem::resize_file(path, size, error);
		if (error) {
			finalResult = ResultStatus::ioError;
		}
	}


	// Whether Finish has been called.
	bool Finished() const {
		return finished;
	}


	// The result the transfer ended with, as Finish got it (ioError when the file could not be flushed or truncated).
	ResultStatus FinalResult() const {
		return finalResult;
	}


	// The size of the data, as Finish got it.
	uint32 FinalSize() const {
		return finalSize;
	}


	// The CRC-32 of the data, as Finish got it: notSupported when the transfer had none.
	Result<uint32> FinalCrc() const {
		return finalCrc;
	}
};


}
