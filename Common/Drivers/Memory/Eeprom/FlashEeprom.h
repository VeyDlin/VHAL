#pragma once
#include <Utilities/Database/KeyValueStore/KeyValueStore.h>
#include <Drivers/Memory/RandomAccess/IRandomAccessMemory.h>
#include <Drivers/Memory/RawFlash/IRawFlash.h>
#include <Utilities/CompileTime/Require.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>


// A byte-addressed EEPROM of Capacity bytes, emulated over a KeyValueStore on an IRawFlash. It is for the parts without an EEPROM, such as
// the internal flash of the F4, G0 and G4 families, and it is an IRandomAccessMemory, so Record<T> and every other user of the
// contract work on it unchanged.
//
// The device is cut into chunks of ChunkSize bytes, and the key of a chunk is its index. A write that covers part of a chunk merges
// it with the chunk's current content, so a chunk is always whole in the store. A chunk that was never written reads as 0xFF, as an
// erased EEPROM does. A write is cut into groups of whole chunks, and each group is one KeyValueStore::WriteGroup. So after a power cut the
// chunks of a group read all old or all new. A write of up to GetAtomicBytes() bytes is one group at any address, so it is atomic. A
// longer write is cut into groups of g chunks, each of them atomic.
//
//   EEPROM::FlashEeprom<256, 8> eeprom;
//   eeprom.Init(part);
//   IRandomAccessMemory &memory = eeprom;
//
// Lookup: scan (the default) keeps no RAM, and a read scans the active unit of the store. mirror keeps the whole device in RAM, filled
// at Init, so a read is a copy. Init refuses a store that holds another layout, a record of another length or a key past the chunk count,
// with invalidData and without writing anything. Format empties such a store, so the device can be used again.
namespace Eeprom {
	// How a read finds the bytes of a chunk. scan keeps no RAM, and a read scans the store. mirror keeps Capacity bytes of RAM.
	enum class Lookup : uint8 {
		scan,
		mirror
	};


	// The compile-time checks of the emulation: a chunk is 4 to 64 bytes, the capacity is a whole number of chunks, and the chunk count
	// is at most the keys the store takes below its reserved range.
	template<uint32 Capacity, uint32 ChunkSize>
	constexpr bool FlashEepromChecked() {
		Require<"FlashEeprom: ChunkSize is outside 4 to 64 bytes">(ChunkSize >= 4 && ChunkSize <= 64);
		Require<"FlashEeprom: Capacity is not a whole number of chunks">(ChunkSize == 0 || Capacity % ChunkSize == 0);
		Require<"FlashEeprom: the chunk count is more than the keys the store takes">(
			ChunkSize == 0 || Capacity / ChunkSize <= static_cast<uint32>(KeyValueStore<1>::FirstReservedKey));
		return true;
	}


	template<uint32 Capacity, uint32 ChunkSize = 8, Lookup lookup = Lookup::scan>
	class FlashEeprom : public IRandomAccessMemory {
	private:
		static_assert(FlashEepromChecked<Capacity, ChunkSize>(), "FlashEeprom: ChunkSize, Capacity or the chunk count is out of range");
		static constexpr uint32 chunkCount = ChunkSize == 0 ? 0 : Capacity / ChunkSize;
		static constexpr uint32 mirrorBytes = lookup == Lookup::mirror ? Capacity : 0;
		using Chunk = std::array<uint8, ChunkSize>;
		using MirrorStorage = std::array<uint8, mirrorBytes>;
		using GroupItem = typename KeyValueStore<ChunkSize>::GroupItem;

		KeyValueStore<ChunkSize> store;
		bool ready = false;
		uint32 groupChunks = 0;
		[[no_unique_address]] MirrorStorage mirror{};


	public:
		// Attaches the emulation to a part and recovers its store. The store must fit the live chunks, the copy-complete record and one more
		// record in one erase unit; otherwise Init returns outOfMemory and the part is not written. Returns invalidParameter for a
		// geometry the store refuses, noInit for a part of capacity 0, and invalidData for a store of another layout.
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

			status = store.Init(part);
			if (status != ResultStatus::ok) {
				return status;
			}

			status = Recover();
			if (status != ResultStatus::ok) {
				return status;
			}

			ready = true;
			return ResultStatus::ok;
		}


		// The capacity of the emulated device, or 0 before a successful Init.
		uint32 GetCapacity() const override {
			return ready ? Capacity : 0;
		}


		// The largest write that is atomic at any address: a write of this many bytes covers at most groupChunks chunks, so it is one
		// group of the store. It is 0 before a successful Init.
		uint32 GetAtomicBytes() const {
			return ready ? (groupChunks - 1) * ChunkSize + 1 : 0;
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


		// Writes data.size() bytes at address. The range is cut into groups of at most GetAtomicBytes() bytes' worth of chunks, and each
		// group is one atomic write of the store. A chunk that a group covers only in part is read first, so its other bytes keep their
		// values. The first failure stops the write and is returned; the groups before it stay written.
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
				uint32 limit = std::min(chunkCount, at / ChunkSize + groupChunks);
				uint64 groupEnd = static_cast<uint64>(limit) * ChunkSize;
				std::size_t take = std::min(data.size() - done, static_cast<std::size_t>(groupEnd - at));

				ResultStatus status = WriteGroupAt(at, data.subspan(done, take));
				if (status != ResultStatus::ok) {
					return status;
				}

				done += take;
			}

			return ResultStatus::ok;
		}


		// Empties the store, so that the device reads as erased. It also brings back a device that Init refused with invalidData. Returns
		// noInit when the store was never configured, as for a device too small for a store.
		ResultStatus Format() {
			ready = false;

			ResultStatus status = store.Format();
			if (status != ResultStatus::ok) {
				return status;
			}

			if constexpr (lookup == Lookup::mirror) {
				mirror.fill(0xFF);
			}

			ready = true;
			return ResultStatus::ok;
		}


	private:
		// Sizes the groups from the unit layout of KeyValueStore. The live chunks take chunkCount records of a unit, so a group has the records
		// that are left. Init returns outOfMemory when not even one record is left.
		ResultStatus CheckFit(const RawFlashGeometry& geometry) {
			if (geometry.eraseSize == 0 || geometry.writeUnit == 0) {
				return ResultStatus::invalidParameter;
			}

			uint32 room = KeyValueStore<ChunkSize>::UnitRoom(geometry);
			uint32 record = KeyValueStore<ChunkSize>::RecordBytes(ChunkSize, geometry.writeUnit);
			uint32 records = room / record;

			if (records < chunkCount + 1) {
				return ResultStatus::outOfMemory;
			}

			groupChunks = records - chunkCount;
			return ResultStatus::ok;
		}


		// Reads the bytes of a chunk. A chunk with no record, or a record of another length, reads as 0xFF.
		ResultStatus ReadChunk(uint32 chunk, Chunk& content) {
			if constexpr (lookup == Lookup::mirror) {
				std::copy_n(mirror.data() + static_cast<std::size_t>(chunk) * ChunkSize, ChunkSize, content.data());
				return ResultStatus::ok;
			} else {
				uint32 length = 0;
				ResultStatus status = store.Read(static_cast<uint16>(chunk), std::span<uint8>(content), length);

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


		// True when the chunk lies inside the size bytes from address.
		static bool Covers(uint32 chunk, uint32 address, std::size_t size) {
			uint64 start = static_cast<uint64>(chunk) * ChunkSize;
			return start >= address && start + ChunkSize <= static_cast<uint64>(address) + static_cast<uint64>(size);
		}


		// Reads a chunk, then lays the bytes of data that fall in that chunk over its content.
		ResultStatus MergeChunk(uint32 chunk, uint32 address, std::span<const uint8> data, Chunk& content) {
			ResultStatus status = ReadChunk(chunk, content);
			if (status != ResultStatus::ok) {
				return status;
			}

			uint64 chunkStart = static_cast<uint64>(chunk) * ChunkSize;
			uint64 dataStart = static_cast<uint64>(address);
			uint64 dataEnd = dataStart + static_cast<uint64>(data.size());
			uint64 from = std::max(chunkStart, dataStart);
			uint64 to = std::min(chunkStart + ChunkSize, dataEnd);

			for (uint64 at = from; at < to; at++) {
				content[static_cast<std::size_t>(at - chunkStart)] = data[static_cast<std::size_t>(at - dataStart)];
			}

			return ResultStatus::ok;
		}


		// Writes data, which lies in the chunks of one group, as one group of the store. A chunk that data covers in full is written from
		// data. The first and the last chunk are merged with their current content when data covers them in part. The mirror is updated
		// once the group is committed.
		ResultStatus WriteGroupAt(uint32 address, std::span<const uint8> data) {
			uint32 firstChunk = address / ChunkSize;
			uint32 lastChunk = (address + static_cast<uint32>(data.size()) - 1) / ChunkSize;
			uint32 count = lastChunk - firstChunk + 1;

			bool headMerged = !Covers(firstChunk, address, data.size());
			bool tailMerged = count > 1 && !Covers(lastChunk, address, data.size());

			Chunk head{};
			Chunk tail{};

			if (headMerged) {
				ResultStatus status = MergeChunk(firstChunk, address, data, head);
				if (status != ResultStatus::ok) {
					return status;
				}
			}

			if (tailMerged) {
				ResultStatus status = MergeChunk(lastChunk, address, data, tail);
				if (status != ResultStatus::ok) {
					return status;
				}
			}

			auto source = [&](uint32 index) -> GroupItem {
				GroupItem item;
				item.key = static_cast<uint16>(firstChunk + index);

				if (index == 0 && headMerged) {
					item.payload = std::span<const uint8>(head);
				} else if (index + 1 == count && tailMerged) {
					item.payload = std::span<const uint8>(tail);
				} else {
					uint32 chunkStart = (firstChunk + index) * ChunkSize;
					item.payload = data.subspan(chunkStart - address, ChunkSize);
				}

				return item;
			};

			ResultStatus status = store.WriteGroup(count, source);
			if (status != ResultStatus::ok) {
				return status;
			}

			if constexpr (lookup == Lookup::mirror) {
				for (uint32 index = 0; index < count; index++) {
					GroupItem item = source(index);
					std::copy_n(item.payload.data(), ChunkSize, mirror.data() + static_cast<std::size_t>(item.key) * ChunkSize);
				}
			}

			return ResultStatus::ok;
		}


		// Walks the live records of the store once. A key past the chunk count, or a record whose length is not ChunkSize, is another layout:
		// the device is then not ready, and Init returns invalidData. The mirror is filled in the same walk.
		ResultStatus Recover() {
			if constexpr (lookup == Lookup::mirror) {
				mirror.fill(0xFF);
			}

			bool foreign = false;

			ResultStatus status = store.ForEach([&](uint16 key, std::span<const uint8> payload) -> void {
				if (payload.size() != ChunkSize || static_cast<uint32>(key) >= chunkCount) {
					foreign = true;
					return;
				}

				if constexpr (lookup == Lookup::mirror) {
					std::copy_n(payload.data(), ChunkSize, mirror.data() + static_cast<std::size_t>(key) * ChunkSize);
				}
			});

			if (status != ResultStatus::ok) {
				return status;
			}

			return foreign ? ResultStatus::invalidData : ResultStatus::ok;
		}
	};
}
