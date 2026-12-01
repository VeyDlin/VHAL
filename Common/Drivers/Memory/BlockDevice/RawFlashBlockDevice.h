#pragma once
#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Drivers/Memory/RawFlash/IRawFlash.h>
#include <array>
#include <cstddef>
#include <span>


// A block device over a raw flash part, with one 4 KB write-back buffer. The part's erase unit is 4 KB, so the buffer holds one unit.
//
// The block size is a divisor of the 4 KB unit (512, 1024, 2048 or 4096), or a whole multiple of it up to 64 KiB. Any other size
// is refused by Attach with invalidParameter.
//   - A divisor block shares its unit with the other blocks of that unit. A write fills the buffer; the unit is erased and written
//     when a write moves to another unit, or on Sync. A write that covers the unit in full does not read it first.
//   - A multiple of the unit (4096 included) covers whole units and never shares one. Each unit of a write is erased once and
//     programmed from the caller's span at the write, with no read and no buffer.
//
// The part is named by the raw flash object. Attach checks its geometry, which must be byte-addressed (addressUnit 1), with a 4 KB
// erase unit and a program unit that divides 4 KB. The waits are the caller's bounds from the part's datasheet maxima.
//
// Sync flushes the buffer. A unit the part refuses as protected is dropped with readOnly, so the sync that writes it returns readOnly
// and the other units still write. IsReadOnly reports ok; the refusal is the signal for a write into a protected region.
//
//   RawFlashBlockDevice::Config diskConfig;
//   diskConfig.blockSize = 512;
//   RawFlashBlockDevice disk(flash, diskConfig);
//   ResultStatus attached = disk.Attach();
class RawFlashBlockDevice : public IBlockDevice {
public:
	struct Config {
		uint32 blockSize = 512;             // A divisor of 4096 (512 to 4096), or a multiple of 4096 up to 65536.
		uint32 eraseTimeoutMs = 400;        // The longest 4 KB erase of the part.
		uint32 programTimeoutMs = 5;        // The longest page program of the part.
	};


private:
	static constexpr uint32 unitBytes = 4096;
	static constexpr uint32 maxBlockBytes = 65536;
	static constexpr uint64 maxBlockCount = 0xFFFFFFFFu;

	IRawFlash& flash;
	Config config;
	uint32 blockCount = 0;
	bool attached = false;
	std::array<uint8, unitBytes> buffer{};
	uint32 bufferUnit = 0;
	bool bufferValid = false;
	bool bufferDirty = false;


public:
	RawFlashBlockDevice(IRawFlash& rawFlash, Config settings) : flash(rawFlash), config(settings) {
	}


	// Checks the part and the block size, and sets the block count. noInit when the part is not initialised.
	ResultStatus Attach() {
		RawFlashGeometry geometry = flash.GetGeometry();
		if (geometry.capacity == 0) {
			return ResultStatus::noInit;
		}

		if (geometry.addressUnit != 1) {
			return ResultStatus::notSupported;
		}

		if (geometry.eraseSize != unitBytes || geometry.programSize == 0 || unitBytes % geometry.programSize != 0) {
			return ResultStatus::invalidParameter;
		}

		if (!BlockSizeValid(config.blockSize)) {
			return ResultStatus::invalidParameter;
		}

		uint64 count = geometry.capacity / config.blockSize;
		if (count == 0) {
			return ResultStatus::invalidParameter;
		}

		if (count > maxBlockCount) {
			return ResultStatus::notSupported;
		}

		blockCount = static_cast<uint32>(count);
		bufferValid = false;
		bufferDirty = false;
		attached = true;
		return ResultStatus::ok;
	}


	uint32 GetBlockSize() const override {
		return config.blockSize;
	}


	uint32 GetBlockCount() const override {
		return blockCount;
	}


	ResultStatus Read(uint32 firstBlock, std::span<uint8> data) override {
		if (!attached) {
			return ResultStatus::noInit;
		}

		ResultStatus status = CheckRange(config.blockSize, blockCount, firstBlock, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		uint64 position = static_cast<uint64>(firstBlock) * config.blockSize;
		std::span<uint8> remaining = data;
		while (!remaining.empty()) {
			uint32 unit = static_cast<uint32>(position / unitBytes);
			uint32 offset = static_cast<uint32>(position % unitBytes);
			std::size_t chunk = ChunkOf(remaining.size(), offset);

			if (bufferValid && bufferUnit == unit) {
				for (std::size_t index = 0; index < chunk; index++) {
					remaining[index] = buffer[offset + index];
				}
			} else {
				status = ReadBytes(position, remaining.first(chunk));
				if (status != ResultStatus::ok) {
					return status;
				}
			}

			remaining = remaining.subspan(chunk);
			position += chunk;
		}

		return ResultStatus::ok;
	}


	ResultStatus Write(uint32 firstBlock, std::span<const uint8> data) override {
		if (!attached) {
			return ResultStatus::noInit;
		}

		ResultStatus status = CheckRange(config.blockSize, blockCount, firstBlock, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		uint64 position = static_cast<uint64>(firstBlock) * config.blockSize;
		if (WriteThrough()) {
			return WriteWholeUnits(position, data);
		}

		return WriteBuffered(position, data);
	}


	ResultStatus Sync() override {
		if (!attached) {
			return ResultStatus::noInit;
		}

		return FlushBuffer();
	}


	ResultStatus IsReadOnly() override {
		return ResultStatus::ok;
	}


	// ok while the part answers its identification.
	ResultStatus IsPresent() override {
		RawFlashIdentity identity;
		ResultStatus status = flash.Identify(identity);
		if (status == ResultStatus::notRecognized) {
			return ResultStatus::ok;
		}
		return status;
	}


private:
	static bool BlockSizeValid(uint32 size) {
		if (size >= 512 && size <= unitBytes && unitBytes % size == 0) {
			return true;
		}

		return size > unitBytes && size <= maxBlockBytes && size % unitBytes == 0;
	}


	bool WriteThrough() const {
		return config.blockSize % unitBytes == 0;
	}


	// The bytes of a range that fall in one unit, from offset to the unit's end or the range's end.
	static std::size_t ChunkOf(std::size_t remainingBytes, uint32 offset) {
		std::size_t room = unitBytes - offset;
		return remainingBytes < room ? remainingBytes : room;
	}


	ResultStatus ReadBytes(uint64 position, std::span<uint8> out) {
		RawFlashAddress address;
		address.unit = static_cast<uint32>(position);
		return flash.Read(address, out);
	}


	// A part's refusal of an access to a protected region is the medium's read-only state, as IBlockDevice reports it.
	static ResultStatus AsReadOnly(ResultStatus status) {
		return status == ResultStatus::accessError ? ResultStatus::readOnly : status;
	}


	ResultStatus EraseUnit(uint32 unit) {
		RawFlashAddress address;
		address.unit = unit * unitBytes;
		ResultStatus status = flash.Erase(address);
		if (status != ResultStatus::ok) {
			return AsReadOnly(status);
		}

		return flash.WaitReady(config.eraseTimeoutMs);
	}


	// Programs one unit from its 4 KB image, one program unit at a time, and waits for each program.
	ResultStatus ProgramUnit(uint32 unit, std::span<const uint8> image) {
		uint32 pageBytes = flash.GetGeometry().programSize;
		for (uint32 offset = 0; offset < unitBytes; offset += pageBytes) {
			RawFlashAddress address;
			address.unit = unit * unitBytes + offset;
			ResultStatus status = flash.Program(address, image.subspan(offset, pageBytes));
			if (status != ResultStatus::ok) {
				return AsReadOnly(status);
			}

			status = flash.WaitReady(config.programTimeoutMs);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		return ResultStatus::ok;
	}


	// A multiple of the unit: each unit of the range is erased once and programmed from the caller's span.
	ResultStatus WriteWholeUnits(uint64 position, std::span<const uint8> data) {
		std::span<const uint8> remaining = data;
		while (!remaining.empty()) {
			uint32 unit = static_cast<uint32>(position / unitBytes);
			if (bufferValid && bufferUnit == unit) {
				bufferValid = false;
				bufferDirty = false;
			}

			ResultStatus status = EraseUnit(unit);
			if (status != ResultStatus::ok) {
				return status;
			}

			status = ProgramUnit(unit, remaining.first(unitBytes));
			if (status != ResultStatus::ok) {
				return status;
			}

			remaining = remaining.subspan(unitBytes);
			position += unitBytes;
		}

		return ResultStatus::ok;
	}


	// A divisor of the unit: the write goes into the buffer. A unit the buffer does not hold is flushed first, and it is loaded
	// first unless the write covers it in full.
	ResultStatus WriteBuffered(uint64 position, std::span<const uint8> data) {
		std::span<const uint8> remaining = data;
		while (!remaining.empty()) {
			uint32 unit = static_cast<uint32>(position / unitBytes);
			uint32 offset = static_cast<uint32>(position % unitBytes);
			std::size_t chunk = ChunkOf(remaining.size(), offset);

			if (!bufferValid || bufferUnit != unit) {
				ResultStatus status = FlushBuffer();
				if (status != ResultStatus::ok) {
					return status;
				}

				bool whole = offset == 0 && chunk == unitBytes;
				if (!whole) {
					status = ReadBytes(static_cast<uint64>(unit) * unitBytes, std::span<uint8>(buffer));
					if (status != ResultStatus::ok) {
						return status;
					}
				}

				bufferUnit = unit;
				bufferValid = true;
			}

			for (std::size_t index = 0; index < chunk; index++) {
				buffer[offset + index] = remaining[index];
			}
			bufferDirty = true;

			remaining = remaining.subspan(chunk);
			position += chunk;
		}

		return ResultStatus::ok;
	}


	// Writes the buffered unit back when it is dirty. The buffer keeps the unit's image, so a read still sees it.
	ResultStatus FlushBuffer() {
		if (!bufferDirty) {
			return ResultStatus::ok;
		}

		ResultStatus status = EraseUnit(bufferUnit);
		if (status == ResultStatus::readOnly) {
			DiscardBuffer();
			return status;
		}

		if (status != ResultStatus::ok) {
			return status;
		}

		status = ProgramUnit(bufferUnit, std::span<const uint8>(buffer));
		if (status == ResultStatus::readOnly) {
			DiscardBuffer();
			return status;
		}

		if (status != ResultStatus::ok) {
			return status;
		}

		bufferDirty = false;
		return ResultStatus::ok;
	}


	// A refused unit is dropped: its write was not accepted, and the buffer must not hold it for the next call. A timeout or another
	// error keeps the unit dirty, so a later Sync can try again.
	void DiscardBuffer() {
		bufferDirty = false;
		bufferValid = false;
	}
};
