#pragma once
#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Utilities/Data/ByteOrderCodec.h>
#include <Utilities/FileSystem/Partition/PartitionTable.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>


// The legacy Master Boot Record partition table, from UEFI Specification 2.10, 5.2.1 (Table 5.1 and Table 5.2) and the MBR
// partition table article, "Partition tables entries": the signature 0xAA55 at byte 510 of the first logical block, and four
// 16-byte records at byte 446. A record holds the partition type at byte 4, the first LBA at byte 8 and the LBA count at
// byte 12, all little-endian.
//
// A record of type zero or count zero is not in use and is skipped. A record of type 0xEE is the protective MBR of a GPT disk
// (UEFI 2.10, 5.2.3, Table 5.4), not an MBR partition, so Detect returns notRecognized and a later scheme may read the GPT. The
// record must lie inside the medium, and the records must not overlap.
//
// Detect reads the first block, so scratch holds at least one block of the device.
class MbrPartitionScheme {
public:
	static constexpr uint32 recordOffset = 446;
	static constexpr uint32 recordCount = 4;
	static constexpr uint32 recordSize = 16;
	static constexpr uint32 signatureOffset = 510;
	static constexpr uint8 protectiveType = 0xEE;


	// Whether the first logical block ends with the MBR signature 0x55 0xAA.
	static bool HasSignature(std::span<const uint8> sector) {
		return sector.size() >= signatureOffset + 2 && sector[signatureOffset] == 0x55 && sector[signatureOffset + 1] == 0xAA;
	}


	// Reads the MBR and adds its partitions to table. ok, notRecognized when the block holds no MBR or holds a protective MBR,
	// invalidData when a record lies past the end of the medium or overlaps another, filled when the table is too small, or the
	// error of the read. scratch must hold at least one block.
	template<uint32 MaxPartitions>
	static ResultStatus Detect(IBlockDevice& device, std::span<uint8> scratch, PartitionTable<MaxPartitions>& table) {
		uint32 blockSize = device.GetBlockSize();
		if (blockSize < 512) {
			return ResultStatus::notSupported;
		}

		if (scratch.size() < blockSize) {
			return ResultStatus::invalidParameter;
		}

		ResultStatus status = device.Read(0, scratch.first(blockSize));
		if (status != ResultStatus::ok) {
			return status;
		}

		std::span<const uint8> sector = scratch.first(blockSize);
		if (!HasSignature(sector)) {
			return ResultStatus::notRecognized;
		}

		uint64 mediumBlocks = device.GetBlockCount();
		for (uint32 index = 0; index < recordCount; index++) {
			std::size_t offset = recordOffset + index * recordSize;
			uint8 type = sector[offset + 4];
			uint32 firstBlock = ByteOrderCodec::Get<uint32, ByteOrder::little>(sector, offset + 8);
			uint32 blockCount = ByteOrderCodec::Get<uint32, ByteOrder::little>(sector, offset + 12);

			if (type == 0 || blockCount == 0) {
				continue;
			}

			if (type == protectiveType) {
				return ResultStatus::notRecognized;
			}

			if (static_cast<uint64>(firstBlock) + blockCount > mediumBlocks) {
				return ResultStatus::invalidData;
			}

			status = table.Add({firstBlock, blockCount});
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		return ResultStatus::ok;
	}
};
