#pragma once
#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Utilities/Checksum/CRC/Preset/Crc32IsoHdlc.h>
#include <Utilities/Data/ByteOrderCodec.h>
#include <Utilities/FileSystem/Partition/MbrPartitionScheme.h>
#include <Utilities/FileSystem/Partition/PartitionTable.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


// The GUID Partition Table, from UEFI Specification 2.10, 5.3: a protective MBR at LBA 0 (5.2.3, Table 5.4), a GPT header at
// LBA 1 (5.3.2, Table 5.5), and the partition entry array after it (5.3.3, Table 5.6). A second header at the last LBA is the
// backup, and its entry array lies before it.
//
// The primary header is read first. Its signature, revision, header size, reserved field, its own LBA, its CRC32 and the CRC32 of
// the entry array are checked, and every entry must lie inside the usable range and must not overlap another. When the primary is
// invalidData, the backup header at the last LBA is read and checked the same way, and its partitions are returned. The backup is
// read only then.
//
// The CRC32 is CRC-32/ISO-HDLC (the polynomial 0x04C11DB7, initial value and final XOR all ones), computed over HeaderSize bytes
// of the header with the CRC field at offset 16 zeroed, and over NumberOfPartitionEntries * SizeOfPartitionEntry bytes of the
// entry array. The array CRC covers no padding of its last block.
//
// The block size of the medium is the logical block size of the GPT. A block smaller than 512 bytes is notSupported. A partition
// entry size larger than one block is notSupported, because the entries of a block would have to be buffered.
class GptPartitionScheme {
private:
	struct Header {
		uint32 headerSize = 0;
		uint64 myLba = 0;
		uint64 alternateLba = 0;
		uint64 firstUsableLba = 0;
		uint64 lastUsableLba = 0;
		uint64 entryLba = 0;
		uint32 entryCount = 0;
		uint32 entrySize = 0;
		uint32 entryArrayCrc = 0;
	};


	static constexpr uint32 minimumHeaderSize = 92;
	static constexpr uint32 minimumEntrySize = 128;
	static constexpr uint32 revision = 0x00010000;
	static constexpr uint32 signatureLength = 8;
	static constexpr uint32 headerCrcOffset = 16;
	static constexpr std::size_t entryFirstLbaOffset = 32;
	static constexpr std::size_t entryLastLbaOffset = 40;
	static constexpr std::size_t entryTypeGuidLength = 16;


public:
	// Reads the protective MBR and then the GPT. ok with the partitions of the primary header, or of the backup when the primary
	// is invalidData. notRecognized when the first block is not a protective MBR. When both headers are invalidData, invalidData.
	// filled when a valid table holds more partitions than the table can keep, and notSupported for a block or an entry size the
	// reader does not cover.
	template<uint32 MaxPartitions>
	static ResultStatus Detect(IBlockDevice& device, std::span<uint8> scratch, PartitionTable<MaxPartitions>& table) {
		uint32 blockSize = device.GetBlockSize();
		if (blockSize < 512) {
			return ResultStatus::notSupported;
		}

		if (scratch.size() < blockSize) {
			return ResultStatus::invalidParameter;
		}

		bool protective = false;
		ResultStatus status = ReadProtectiveMbr(device, scratch, protective);
		if (status != ResultStatus::ok) {
			return status;
		}

		uint32 blockCount = device.GetBlockCount();
		if (blockCount < 3) {
			return ResultStatus::invalidData;
		}

		status = ReadTable(device, scratch, 1, table);
		if (status == ResultStatus::ok) {
			return ResultStatus::ok;
		}

		if (status != ResultStatus::invalidData) {
			return status;
		}

		status = ReadTable(device, scratch, blockCount - 1, table);
		if (status == ResultStatus::ok) {
			return ResultStatus::ok;
		}

		return status == ResultStatus::invalidData ? ResultStatus::invalidData : status;
	}


private:
	static ResultStatus ReadProtectiveMbr(IBlockDevice& device, std::span<uint8> scratch, bool& protective) {
		uint32 blockSize = device.GetBlockSize();
		ResultStatus status = device.Read(0, scratch.first(blockSize));
		if (status != ResultStatus::ok) {
			return status;
		}

		std::span<const uint8> sector = scratch.first(blockSize);
		if (!MbrPartitionScheme::HasSignature(sector)) {
			return ResultStatus::notRecognized;
		}

		protective = false;
		for (uint32 index = 0; index < MbrPartitionScheme::recordCount; index++) {
			std::size_t offset = MbrPartitionScheme::recordOffset + index * MbrPartitionScheme::recordSize;
			uint8 type = sector[offset + 4];
			uint32 firstBlock = ByteOrderCodec::Get<uint32, ByteOrder::little>(sector, offset + 8);
			uint32 blockCount = ByteOrderCodec::Get<uint32, ByteOrder::little>(sector, offset + 12);

			if (type != MbrPartitionScheme::protectiveType || blockCount == 0) {
				continue;
			}

			if (firstBlock != 1) {
				return ResultStatus::invalidData;
			}

			protective = true;
		}

		return protective ? ResultStatus::ok : ResultStatus::notRecognized;
	}


	static bool HasSignature(std::span<const uint8> block) {
		const char signature[signatureLength] = {'E', 'F', 'I', ' ', 'P', 'A', 'R', 'T'};
		for (uint32 index = 0; index < signatureLength; index++) {
			if (block[index] != static_cast<uint8>(signature[index])) {
				return false;
			}
		}

		return true;
	}


	// The CRC of the header, with the CRC field itself zero, over the first HeaderSize bytes (5.3.2, Table 5.5).
	static bool HeaderCrcMatches(std::span<const uint8> block, uint32 headerSize, uint32 storedCrc) {
		Checksum::Crc32IsoHdlc crc;
		crc.Add(block.first(headerCrcOffset));
		const std::array<uint8, 4> zero{};
		crc.Add(zero);
		crc.Add(block.subspan(headerCrcOffset + 4, headerSize - headerCrcOffset - 4));
		return crc.Get() == storedCrc;
	}


	static ResultStatus ReadHeader(IBlockDevice& device, std::span<uint8> scratch, uint64 expectedLba, Header& header) {
		uint32 blockSize = device.GetBlockSize();
		uint32 blockCount = device.GetBlockCount();
		if (expectedLba >= blockCount) {
			return ResultStatus::invalidData;
		}

		ResultStatus status = device.Read(static_cast<uint32>(expectedLba), scratch.first(blockSize));
		if (status != ResultStatus::ok) {
			return status;
		}

		std::span<const uint8> block = scratch.first(blockSize);
		if (!HasSignature(block)) {
			return ResultStatus::invalidData;
		}

		if (ByteOrderCodec::Get<uint32, ByteOrder::little>(block, 8) != revision) {
			return ResultStatus::invalidData;
		}

		uint32 headerSize = ByteOrderCodec::Get<uint32, ByteOrder::little>(block, 12);
		if (headerSize < minimumHeaderSize || headerSize > blockSize) {
			return ResultStatus::invalidData;
		}

		if (ByteOrderCodec::Get<uint32, ByteOrder::little>(block, 20) != 0) {
			return ResultStatus::invalidData;
		}

		uint64 myLba = ByteOrderCodec::Get<uint64, ByteOrder::little>(block, 24);
		if (myLba != expectedLba) {
			return ResultStatus::invalidData;
		}

		uint32 storedCrc = ByteOrderCodec::Get<uint32, ByteOrder::little>(block, headerCrcOffset);
		if (!HeaderCrcMatches(block, headerSize, storedCrc)) {
			return ResultStatus::invalidData;
		}

		header.headerSize = headerSize;
		header.myLba = myLba;
		header.alternateLba = ByteOrderCodec::Get<uint64, ByteOrder::little>(block, 32);
		header.firstUsableLba = ByteOrderCodec::Get<uint64, ByteOrder::little>(block, 40);
		header.lastUsableLba = ByteOrderCodec::Get<uint64, ByteOrder::little>(block, 48);
		header.entryLba = ByteOrderCodec::Get<uint64, ByteOrder::little>(block, 72);
		header.entryCount = ByteOrderCodec::Get<uint32, ByteOrder::little>(block, 80);
		header.entrySize = ByteOrderCodec::Get<uint32, ByteOrder::little>(block, 84);
		header.entryArrayCrc = ByteOrderCodec::Get<uint32, ByteOrder::little>(block, 88);

		if (header.alternateLba >= blockCount || header.alternateLba == expectedLba) {
			return ResultStatus::invalidData;
		}

		if (header.firstUsableLba > header.lastUsableLba || header.lastUsableLba >= blockCount) {
			return ResultStatus::invalidData;
		}

		if (header.entrySize < minimumEntrySize || (header.entrySize & (header.entrySize - 1)) != 0) {
			return ResultStatus::invalidData;
		}

		if (header.entrySize > blockSize || blockSize % header.entrySize != 0) {
			return ResultStatus::notSupported;
		}

		uint64 arrayBytes = static_cast<uint64>(header.entryCount) * header.entrySize;
		uint64 arrayBlocks = arrayBytes / blockSize + (arrayBytes % blockSize != 0 ? 1 : 0);
		if (header.entryLba > blockCount || arrayBlocks > blockCount - header.entryLba) {
			return ResultStatus::invalidData;
		}

		if (expectedLba == 1) {
			if (header.entryLba <= 1 || header.entryLba + arrayBlocks > header.firstUsableLba) {
				return ResultStatus::invalidData;
			}
		} else {
			if (header.entryLba <= header.lastUsableLba || header.entryLba + arrayBlocks > expectedLba) {
				return ResultStatus::invalidData;
			}
		}

		return ResultStatus::ok;
	}


	static bool EntryInUse(std::span<const uint8> entry) {
		for (uint32 index = 0; index < entryTypeGuidLength; index++) {
			if (entry[index] != 0) {
				return true;
			}
		}

		return false;
	}


	// Checks the entry array CRC, then reads the entries again and adds every used one to the table.
	template<uint32 MaxPartitions>
	static ResultStatus ReadEntries(
		IBlockDevice& device,
		std::span<uint8> scratch,
		const Header& header,
		PartitionTable<MaxPartitions>& table) {
		uint32 blockSize = device.GetBlockSize();
		uint64 arrayBytes = static_cast<uint64>(header.entryCount) * header.entrySize;
		uint64 arrayBlocks = arrayBytes / blockSize + (arrayBytes % blockSize != 0 ? 1 : 0);

		Checksum::Crc32IsoHdlc crc;
		uint64 remaining = arrayBytes;
		for (uint64 index = 0; index < arrayBlocks; index++) {
			ResultStatus status = device.Read(static_cast<uint32>(header.entryLba + index), scratch.first(blockSize));
			if (status != ResultStatus::ok) {
				return status;
			}

			std::size_t count = remaining < blockSize ? static_cast<std::size_t>(remaining) : blockSize;
			crc.Add(std::span<const uint8>(scratch.data(), count));
			remaining -= count;
		}

		if (crc.Get() != header.entryArrayCrc) {
			return ResultStatus::invalidData;
		}

		uint32 entriesPerBlock = blockSize / header.entrySize;
		uint32 entryIndex = 0;
		for (uint64 blockIndex = 0; blockIndex < arrayBlocks && entryIndex < header.entryCount; blockIndex++) {
			ResultStatus status = device.Read(static_cast<uint32>(header.entryLba + blockIndex), scratch.first(blockSize));
			if (status != ResultStatus::ok) {
				return status;
			}

			for (uint32 slot = 0; slot < entriesPerBlock && entryIndex < header.entryCount; slot++) {
				std::span<const uint8> entry(scratch.data() + static_cast<std::size_t>(slot) * header.entrySize, header.entrySize);
				entryIndex++;

				if (!EntryInUse(entry)) {
					continue;
				}

				uint64 first = ByteOrderCodec::Get<uint64, ByteOrder::little>(entry, entryFirstLbaOffset);
				uint64 last = ByteOrderCodec::Get<uint64, ByteOrder::little>(entry, entryLastLbaOffset);
				if (first > last || first < header.firstUsableLba || last > header.lastUsableLba) {
					return ResultStatus::invalidData;
				}

				status = table.Add({static_cast<uint32>(first), static_cast<uint32>(last - first + 1)});
				if (status != ResultStatus::ok) {
					return status;
				}
			}
		}

		return ResultStatus::ok;
	}


	template<uint32 MaxPartitions>
	static ResultStatus ReadTable(IBlockDevice& device, std::span<uint8> scratch, uint64 headerLba, PartitionTable<MaxPartitions>& table) {
		table.count = 0;
		Header header;
		ResultStatus status = ReadHeader(device, scratch, headerLba, header);
		if (status != ResultStatus::ok) {
			return status;
		}

		return ReadEntries(device, scratch, header, table);
	}
};
