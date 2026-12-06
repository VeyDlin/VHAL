#pragma once
#include <Drivers/Memory/FlashLog/FlashLog.h>
#include <Drivers/Memory/RandomAccess/IRandomAccessMemory.h>
#include <Drivers/Memory/RawFlash/IRawFlash.h>
#include <Utilities/CompileTime/Require.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>


// A byte-addressed EEPROM of Capacity bytes, emulated over a FlashLog on an IRawFlash. It is for the parts without an EEPROM, such as
// the internal flash of the F4, G0 and G4 families, and it is an IRandomAccessMemory, so Record<T> and every other user of the
// contract work on it unchanged.
//
// The device is cut into chunks of ChunkSize bytes, and the key of a chunk is its index. A write that covers part of a chunk merges
// it with the chunk's current content, so a chunk is always whole in the log. A chunk that was never written reads as 0xFF, as an
// erased EEPROM does. A chunk is one log record, so a write that stays inside one chunk is atomic: after a power cut it reads its old
// bytes or its new ones. A write that crosses a chunk edge writes one record per chunk, so a cut leaves the chunks before it new.
//
//   EEPROM::FlashEeprom<256, 8> eeprom;
//   eeprom.Init(part);
//   IRandomAccessMemory &memory = eeprom;
//
// Lookup: scan (the default) keeps no RAM, and a read scans the active unit of the log. mirror keeps the whole device in RAM, filled
// at Init, so a read is a copy. A record whose length is not ChunkSize, which another layout wrote, reads as unwritten in both.
namespace EEPROM {
	// How a read finds the bytes of a chunk. scan keeps no RAM, and a read scans the log. mirror keeps Capacity bytes of RAM.
	enum class Lookup : uint8 {
		scan,
		mirror
	};


	// The compile-time checks of the emulation: a chunk is 4 to 64 bytes, the capacity is a whole number of chunks, and the chunk count
	// is at most the keys the log takes below its reserved range.
	template<uint32 Capacity, uint32 ChunkSize>
	constexpr bool FlashEepromChecked() {
		Require<"FlashEeprom: ChunkSize is outside 4 to 64 bytes">(ChunkSize >= 4 && ChunkSize <= 64);
		Require<"FlashEeprom: Capacity is not a whole number of chunks">(ChunkSize == 0 || Capacity % ChunkSize == 0);
		Require<"FlashEeprom: the chunk count is more than the keys the log takes">(
			ChunkSize == 0 || Capacity / ChunkSize <= static_cast<uint32>(FlashLog<1>::FirstReservedKey));
		return true;
	}


	template<uint32 Capacity, uint32 ChunkSize = 8, Lookup lookup = Lookup::scan>
	class FlashEeprom : public IRandomAccessMemory {
	private:
		static_assert(FlashEepromChecked<Capacity, ChunkSize>(), "FlashEeprom: ChunkSize, Capacity or the chunk count is out of range");
		static constexpr uint32 chunkCount = ChunkSize == 0 ? 0 : Capacity / ChunkSize;
		static constexpr uint32 mirrorBytes = lookup == Lookup::mirror ? Capacity : 0;
		static constexpr uint32 recordHeaderBytes = 8;
		static constexpr uint32 minimumHeaderBytes = 8;
		using Chunk = std::array<uint8, ChunkSize>;
		using MirrorStorage = std::array<uint8, mirrorBytes>;

		FlashLog<ChunkSize> log;
		bool ready = false;
		[[no_unique_address]] MirrorStorage mirror{};


	public:
		// Attaches the emulation to a part and recovers its log. The log must fit the live chunks, the copy-complete record and one more
		// record in one erase unit; otherwise Init returns outOfMemory and the part is not written. Returns invalidParameter for a
		// geometry the log refuses, and noInit for a part of capacity 0.
		ResultStatus Init(IRawFlash& part) {
			ready = false;

			RawFlashGeometry geometry = part.GetGeometry();
			if (geometry.capacity == 0) {
				return ResultStatus::noInit;
			}

			ResultStatus status = CheckFit(geometry);
			if (status != ResultStatus::ok) {
				return status;
			}

			status = log.Init(part);
			if (status != ResultStatus::ok) {
				return status;
			}

			if constexpr (lookup == Lookup::mirror) {
				status = FillMirror();
				if (status != ResultStatus::ok) {
					return status;
				}
			}

			ready = true;
			return ResultStatus::ok;
		}


		// The capacity of the emulated device, or 0 before a successful Init.
		uint32 GetCapacity() const override {
			return ready ? Capacity : 0;
		}


		// Reads data.size() bytes at address. A chunk that was never written reads as 0xFF.
		ResultStatus Read(uint32 address, std::span<uint8> data) override {
			if (!ready) {
				return ResultStatus::noInit;
			}

			ResultStatus range = CheckRange(Capacity, address, data.size());
			if (range != ResultStatus::ok) {
				return range;
			}

			std::size_t done = 0;
			while (done < data.size()) {
				uint32 at = address + static_cast<uint32>(done);
				uint32 chunk = at / ChunkSize;
				uint32 offset = at % ChunkSize;
				std::size_t take = std::min(data.size() - done, static_cast<std::size_t>(ChunkSize - offset));

				Chunk content{};
				ResultStatus status = ReadChunk(chunk, content);
				if (status != ResultStatus::ok) {
					return status;
				}

				for (std::size_t index = 0; index < take; index++) {
					data[done + index] = content[offset + index];
				}

				done += take;
			}

			return ResultStatus::ok;
		}


		// Writes data.size() bytes at address. Each chunk the range touches is written as one log record. A chunk that the range
		// covers only in part is read first, so its other bytes keep their values. The first failure stops the write and is returned.
		ResultStatus Write(uint32 address, std::span<const uint8> data) override {
			if (!ready) {
				return ResultStatus::noInit;
			}

			ResultStatus range = CheckRange(Capacity, address, data.size());
			if (range != ResultStatus::ok) {
				return range;
			}

			std::size_t done = 0;
			while (done < data.size()) {
				uint32 at = address + static_cast<uint32>(done);
				uint32 chunk = at / ChunkSize;
				uint32 offset = at % ChunkSize;
				std::size_t take = std::min(data.size() - done, static_cast<std::size_t>(ChunkSize - offset));

				Chunk content{};
				ResultStatus status = ResultStatus::ok;
				if (take < ChunkSize) {
					status = ReadChunk(chunk, content);
					if (status != ResultStatus::ok) {
						return status;
					}
				}

				for (std::size_t index = 0; index < take; index++) {
					content[offset + index] = data[done + index];
				}

				status = log.Write(static_cast<uint16>(chunk), std::span<const uint8>(content));
				if (status != ResultStatus::ok) {
					return status;
				}

				if constexpr (lookup == Lookup::mirror) {
					std::copy_n(content.data(), ChunkSize, mirror.data() + static_cast<std::size_t>(chunk) * ChunkSize);
				}

				done += take;
			}

			return ResultStatus::ok;
		}


	private:
		// The bytes of a record of payload bytes on a write unit: the record header, then the payload, padded to the write unit.
		static uint64 RecordBytes(uint32 payload, uint32 writeUnit) {
			uint64 bytes = static_cast<uint64>(recordHeaderBytes) + payload;
			return (bytes + writeUnit - 1) / writeUnit * writeUnit;
		}


		// The live chunks, the copy-complete record and one more chunk record must fit in one erase unit with the unit header. This
		// follows the unit layout of FlashLog: a header of the write unit or of 8 bytes, whichever is larger.
		ResultStatus CheckFit(const RawFlashGeometry& geometry) const {
			if (geometry.eraseSize == 0 || geometry.writeUnit == 0) {
				return ResultStatus::invalidParameter;
			}

			uint64 header = geometry.writeUnit > minimumHeaderBytes ? geometry.writeUnit : minimumHeaderBytes;
			uint64 record = RecordBytes(ChunkSize, geometry.writeUnit);
			uint64 complete = RecordBytes(0, geometry.writeUnit);
			uint64 needed = header + static_cast<uint64>(chunkCount) * record + complete + record;

			if (needed > geometry.eraseSize) {
				return ResultStatus::outOfMemory;
			}

			return ResultStatus::ok;
		}


		// Reads the bytes of a chunk. A chunk with no record, or a record of another length, reads as 0xFF.
		ResultStatus ReadChunk(uint32 chunk, Chunk& content) {
			if constexpr (lookup == Lookup::mirror) {
				std::copy_n(mirror.data() + static_cast<std::size_t>(chunk) * ChunkSize, ChunkSize, content.data());
				return ResultStatus::ok;
			} else {
				uint32 length = 0;
				ResultStatus status = log.Read(static_cast<uint16>(chunk), std::span<uint8>(content), length);

				if (status == ResultStatus::notFound || status == ResultStatus::outOfRange) {
					content.fill(0xFF);
					return ResultStatus::ok;
				}

				if (status != ResultStatus::ok) {
					return status;
				}

				if (length != ChunkSize) {
					content.fill(0xFF);
				}

				return ResultStatus::ok;
			}
		}


		// Fills the mirror with 0xFF, then copies the live record of each chunk into it. A key past the chunk count, or a record of
		// another length, is skipped, as ReadChunk skips it.
		ResultStatus FillMirror() {
			mirror.fill(0xFF);

			return log.ForEach([this](uint16 key, std::span<const uint8> payload) -> void {
				if (payload.size() != ChunkSize || static_cast<uint32>(key) >= chunkCount) {
					return;
				}

				std::copy_n(payload.data(), ChunkSize, mirror.data() + static_cast<std::size_t>(key) * ChunkSize);
			});
		}
	};
}
