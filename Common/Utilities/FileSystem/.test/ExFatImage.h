#pragma once
#include <Utilities/DataTypes.h>
#include "FatImage.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>


// An exFAT volume built in memory for the tests, from the exFAT specification and not from the module: the main boot region
// with its checksum (sections 3.1 to 3.4), the FAT (4.1), the allocation bitmap (7.1), the up-case table (7.2), the label (7.3),
// and a root directory whose file and directory sets carry the checksum, the stream extension and the name entries (6 and 7.4 to
// 7.7). A file can be placed through the FAT, contiguously with NoFatChain, or scattered with a free cluster between its clusters,
// and its valid length can be shorter than its data length. The module reads these volumes; the builder reads nothing of the module.

namespace ExFatTest {


constexpr uint64 WholeFile = ~static_cast<uint64>(0);
constexpr uint32 Timestamp = (40U << 25) | (6U << 21) | (10U << 16) | (12U << 11) | 15U;
constexpr uint32 FirstClusterNumber = 2;
constexpr uint32 UpCaseUnits = 0x460;


// One entry of a directory to build. A directory holds children. A file's data is written in full, so the bytes past validLength
// are on the medium and the module must read them as zeros. contiguous sets NoFatChain; scattered leaves a free cluster between
// the file's clusters.
struct EntrySpec {
	std::string name;
	std::vector<uint8> data;
	uint64 validLength = WholeFile;
	bool directory = false;
	bool contiguous = false;
	bool scattered = false;
	std::vector<EntrySpec> children;
};


// Where a built entry lies: its path from the root, and the cluster, the lengths and the flags the module must report.
struct Placed {
	std::string path;
	uint32 firstCluster = 0;
	uint64 dataLength = 0;
	uint64 validLength = 0;
	bool noFatChain = false;
	bool directory = false;
};


// The fields and the layout of the built volume.
struct Layout {
	uint32 sectorBytes = 0;
	uint32 sectorsPerClusterShift = 0;
	uint32 clusterBytes = 0;
	uint32 clusterCount = 0;
	uint32 fatOffsetBytes = 0;
	uint32 heapOffsetBytes = 0;
	uint32 fatSectors = 0;
	uint32 rootFirstCluster = 0;
	uint32 bitmapFirstCluster = 0;
	uint32 upCaseFirstCluster = 0;
	uint32 upCaseDataLength = 0;
	uint64 volumeLength = 0;

	uint64 ClusterOffset(uint32 cluster) const {
		return static_cast<uint64>(heapOffsetBytes) + static_cast<uint64>(cluster - FirstClusterNumber) * clusterBytes;
	}
};


// The up-case mapping of the test table: the lower-case ASCII and Latin-1 letters, and the Cyrillic letters а to я and ѐ to џ, map
// to their upper-case forms; every other unit maps to itself. The table covers the units below UpCaseUnits.
inline uint16 UpCaseOf(uint16 unit) {
	if (unit >= 'a' && unit <= 'z') {
		return static_cast<uint16>(unit - 32);
	}

	if (unit >= 0xE0 && unit <= 0xFE && unit != 0xF7) {
		return static_cast<uint16>(unit - 32);
	}

	if (unit >= 0x430 && unit <= 0x44F) {
		return static_cast<uint16>(unit - 32);
	}

	if (unit >= 0x450 && unit <= 0x45F) {
		return static_cast<uint16>(unit - 80);
	}

	return unit;
}


// The name hash of an up-cased name (section 7.6.4): the bytes of the units, low byte first, through the rotate sum.
inline uint16 NameHashOf(const std::vector<uint16>& upCased) {
	uint16 hash = 0;
	for (uint16 unit : upCased) {
		for (uint32 part = 0; part < 2; part++) {
			uint8 value = static_cast<uint8>(part == 0 ? (unit & 0xFF) : (unit >> 8));
			hash = static_cast<uint16>(((hash & 1) != 0 ? 0x8000 : 0) + (hash >> 1) + value);
		}
	}

	return hash;
}


// The checksum of a directory entry set (section 6.3.3): every byte of the set except the two bytes of the primary's SetChecksum.
inline uint16 SetChecksumOf(const std::vector<uint8>& set) {
	uint16 sum = 0;
	for (std::size_t index = 0; index < set.size(); index++) {
		if (index == 2 || index == 3) {
			continue;
		}

		sum = static_cast<uint16>(((sum & 1) != 0 ? 0x8000 : 0) + (sum >> 1) + set[index]);
	}

	return sum;
}


class Image {
public:
	// sectorShift is 9 to 12. The clusters are 2^sectorsPerClusterShift sectors, and clusterCount is the size of the cluster heap. The
	// volume is at least 1 MiB, as section 3.1.5 requires, so a small heap is padded with excess space.
	Image(uint32 sectorShift, uint32 sectorsPerClusterShift, uint32 clusterCount) : shift(sectorShift) {
		layout.sectorBytes = 1U << sectorShift;
		layout.sectorsPerClusterShift = sectorsPerClusterShift;
		layout.clusterBytes = layout.sectorBytes << sectorsPerClusterShift;
		layout.clusterCount = clusterCount;
		uint64 fatBytes = (static_cast<uint64>(clusterCount) + 2) * 4;
		layout.fatSectors = static_cast<uint32>((fatBytes + layout.sectorBytes - 1) >> sectorShift);
		uint32 fatSector = 32;
		uint32 heapSector = fatSector + layout.fatSectors;
		layout.fatOffsetBytes = fatSector << sectorShift;
		layout.heapOffsetBytes = heapSector << sectorShift;
		uint64 heapEnd = static_cast<uint64>(heapSector) + (static_cast<uint64>(clusterCount) << sectorsPerClusterShift);
		uint64 minimumSectors = (static_cast<uint64>(1) << 20) >> sectorShift;
		layout.volumeLength = heapEnd > minimumSectors ? heapEnd : minimumSectors;
		used.assign(static_cast<std::size_t>(clusterCount) + FirstClusterNumber, false);
		bytes.assign(static_cast<std::size_t>(layout.volumeLength) << sectorShift, 0);
		WriteEntry(0, 0xFFFFFFF8U);
		WriteEntry(1, 0xFFFFFFFFU);
	}


	// Builds the volume: the structures in the root first, then the entries of the root in the order given.
	void Build(const std::vector<EntrySpec>& root, bool withLabel = true) {
		uint64 bitmapBytes = (static_cast<uint64>(layout.clusterCount) + 7) / 8;
		std::vector<uint32> bitmapChain = AllocateChain(AllocationCount(bitmapBytes), AllocationMode::chain);
		layout.bitmapFirstCluster = bitmapChain.front();

		std::vector<uint8> upCase = UpCaseTable();
		std::vector<uint32> upCaseChain = AllocateChain(AllocationCount(upCase.size()), AllocationMode::chain);
		layout.upCaseFirstCluster = upCaseChain.front();
		layout.upCaseDataLength = static_cast<uint32>(upCase.size());
		WriteChain(upCaseChain);
		WriteClusters(upCaseChain, upCase);
		upCaseChecksum = TableChecksum(upCase);

		std::vector<uint8> rootEntries;
		AppendRootStructure(rootEntries, bitmapBytes, withLabel);
		std::vector<uint8> sets = SetsOf(root, "/");
		rootEntries.insert(rootEntries.end(), sets.begin(), sets.end());
		std::vector<uint32> rootChain = AllocateChain(AllocationCount(rootEntries.size()), AllocationMode::chain);
		layout.rootFirstCluster = rootChain.front();
		WriteChain(rootChain);
		WriteClusters(rootChain, rootEntries);

		WriteBitmap(bitmapChain);
		WriteBoot();
	}


	const Layout& GetLayout() const {
		return layout;
	}


	std::vector<uint8>& Bytes() {
		return bytes;
	}


	const std::vector<uint8>& Bytes() const {
		return bytes;
	}


	const std::vector<Placed>& Placements() const {
		return placed;
	}


	// The clusters of a chain, from its first cluster through the FAT, for the tests that check the placement.
	std::vector<uint32> ChainOf(uint32 firstCluster) const {
		std::vector<uint32> chain;
		uint32 cluster = firstCluster;
		while (cluster >= FirstClusterNumber && cluster <= layout.clusterCount + 1 && chain.size() <= layout.clusterCount) {
			chain.push_back(cluster);
			cluster = ReadEntry(cluster);
		}

		return chain;
	}


private:
	enum class AllocationMode {
		chain,
		contiguous,
		scattered,
	};


	uint32 ReadEntry(uint32 index) const {
		std::size_t at = static_cast<std::size_t>(layout.fatOffsetBytes) + static_cast<std::size_t>(index) * 4;
		return static_cast<uint32>(bytes[at]) | (static_cast<uint32>(bytes[at + 1]) << 8) | (static_cast<uint32>(bytes[at + 2]) << 16) | (static_cast<uint32>(bytes[at + 3]) << 24);
	}


	void WriteEntry(uint32 index, uint32 value) {
		std::size_t at = static_cast<std::size_t>(layout.fatOffsetBytes) + static_cast<std::size_t>(index) * 4;
		for (uint32 part = 0; part < 4; part++) {
			bytes[at + part] = static_cast<uint8>(value >> (8 * part));
		}
	}


	uint64 AllocationCount(uint64 byteCount) const {
		uint64 count = (byteCount + layout.clusterBytes - 1) / layout.clusterBytes;
		return count == 0 ? 1 : count;
	}


	// The clusters of a chain. A chain takes the first free clusters; a scattered chain takes every other one, so the free cluster
	// between two of its clusters stays free for the next file; a contiguous chain is the first run of free clusters of its length.
	std::vector<uint32> AllocateChain(uint64 count, AllocationMode mode) {
		std::vector<uint32> chain;
		if (mode == AllocationMode::contiguous) {
			for (uint64 start = FirstClusterNumber; start + count <= static_cast<uint64>(layout.clusterCount) + FirstClusterNumber; start++) {
				bool free = true;
				for (uint64 offset = 0; offset < count && free; offset++) {
					free = !used[static_cast<std::size_t>(start + offset)];
				}

				if (free) {
					for (uint64 offset = 0; offset < count; offset++) {
						chain.push_back(static_cast<uint32>(start + offset));
						used[static_cast<std::size_t>(start + offset)] = true;
					}

					return chain;
				}
			}

			throw std::runtime_error("ExFatTest: no contiguous run of clusters");
		}

		std::size_t cluster = FirstClusterNumber;
		for (uint64 index = 0; index < count; index++) {
			while (cluster < used.size() && used[cluster]) {
				cluster++;
			}

			if (cluster >= used.size()) {
				throw std::runtime_error("ExFatTest: the cluster heap is full");
			}

			chain.push_back(static_cast<uint32>(cluster));
			used[cluster] = true;
			cluster += mode == AllocationMode::scattered ? 2 : 1;
		}

		return chain;
	}


	// The FAT entries of a chain: each names the next cluster, and the last is the end of the chain.
	void WriteChain(const std::vector<uint32>& chain) {
		for (std::size_t index = 0; index < chain.size(); index++) {
			uint32 next = index + 1 < chain.size() ? chain[index + 1] : 0xFFFFFFFFU;
			WriteEntry(chain[index], next);
		}
	}


	// Writes the data over the clusters of a chain, in order, and zero-fills the rest of the last cluster.
	void WriteClusters(const std::vector<uint32>& chain, const std::vector<uint8>& data) {
		std::size_t offset = 0;
		for (uint32 cluster : chain) {
			std::size_t at = static_cast<std::size_t>(layout.ClusterOffset(cluster));
			for (uint32 index = 0; index < layout.clusterBytes && offset < data.size(); index++, offset++) {
				bytes[at + index] = data[offset];
			}
		}
	}


	std::vector<uint8> UpCaseTable() const {
		std::vector<uint8> table(static_cast<std::size_t>(UpCaseUnits) * 2, 0);
		for (uint32 unit = 0; unit < UpCaseUnits; unit++) {
			uint16 mapped = UpCaseOf(static_cast<uint16>(unit));
			table[unit * 2] = static_cast<uint8>(mapped & 0xFF);
			table[unit * 2 + 1] = static_cast<uint8>(mapped >> 8);
		}

		return table;
	}


	// The table checksum of the up-case table (section 7.2.2), with the same rotate as the boot checksum.
	static uint32 TableChecksum(const std::vector<uint8>& table) {
		uint32 checksum = 0;
		for (uint8 value : table) {
			checksum = ((checksum & 1) != 0 ? 0x80000000U : 0U) + (checksum >> 1) + value;
		}

		return checksum;
	}


	// The entries that describe the bitmap, the up-case table and the label: each is one entry, in the root before the sets.
	void AppendRootStructure(std::vector<uint8>& entries, uint64 bitmapBytes, bool withLabel) const {
		std::vector<uint8> bitmap(32, 0);
		bitmap[0] = 0x81;
		Put(bitmap, 20, layout.bitmapFirstCluster, 4);
		Put(bitmap, 24, bitmapBytes, 8);
		entries.insert(entries.end(), bitmap.begin(), bitmap.end());

		std::vector<uint8> upCase(32, 0);
		upCase[0] = 0x82;
		Put(upCase, 4, upCaseChecksum, 4);
		Put(upCase, 20, layout.upCaseFirstCluster, 4);
		Put(upCase, 24, layout.upCaseDataLength, 8);
		entries.insert(entries.end(), upCase.begin(), upCase.end());

		if (withLabel) {
			const std::array<uint16, 10> label = {'V', 'H', 'A', 'L', ' ', 'E', 'X', 'F', 'A', 'T'};
			std::vector<uint8> entry(32, 0);
			entry[0] = 0x83;
			entry[1] = static_cast<uint8>(label.size());
			for (std::size_t index = 0; index < label.size(); index++) {
				Put(entry, 2 + index * 2, label[index], 2);
			}

			entries.insert(entries.end(), entry.begin(), entry.end());
		}
	}


	// The entry sets of the children of one directory. A sub-directory is written to its own clusters here, before its set, and its
	// set names those clusters. The result is the bytes of the sets, which the caller writes into the directory it describes.
	std::vector<uint8> SetsOf(const std::vector<EntrySpec>& children, const std::string& prefix) {
		std::vector<uint8> entries;
		for (const EntrySpec& child : children) {
			std::string path = prefix + child.name;
			Placed record;
			record.path = path;
			record.directory = child.directory;
			if (child.directory) {
				std::vector<uint8> inner = SetsOf(child.children, path + "/");
				uint32 cluster = 0;
				uint64 length = WriteDirectory(inner, cluster);
				record.firstCluster = cluster;
				record.dataLength = length;
				record.validLength = length;
			} else {
				WriteFile(child, record);
			}

			std::vector<uint8> set = FileSet(child, record);
			entries.insert(entries.end(), set.begin(), set.end());
			placed.push_back(record);
		}

		return entries;
	}


	// Writes the bytes of a directory to its own chain and returns the length of that chain in bytes.
	uint64 WriteDirectory(const std::vector<uint8>& entries, uint32& firstCluster) {
		std::vector<uint32> chain = AllocateChain(AllocationCount(entries.size()), AllocationMode::chain);
		WriteChain(chain);
		WriteClusters(chain, entries);
		firstCluster = chain.front();
		return static_cast<uint64>(chain.size()) * layout.clusterBytes;
	}


	// A file's data, through its chain, contiguously or scattered. An empty file has no cluster.
	void WriteFile(const EntrySpec& file, Placed& record) {
		record.dataLength = file.data.size();
		record.validLength = file.validLength == WholeFile ? record.dataLength : file.validLength;
		record.noFatChain = file.contiguous;
		if (file.data.empty()) {
			record.firstCluster = 0;
			return;
		}

		AllocationMode mode = file.contiguous ? AllocationMode::contiguous : (file.scattered ? AllocationMode::scattered : AllocationMode::chain);
		std::vector<uint32> chain = AllocateChain(AllocationCount(file.data.size()), mode);
		record.firstCluster = chain.front();
		if (!file.contiguous) {
			WriteChain(chain);
		}

		WriteClusters(chain, file.data);
	}


	// The directory set of a file or a directory: the file entry, the stream extension and the name entries, with the checksum.
	std::vector<uint8> FileSet(const EntrySpec& item, const Placed& record) const {
		std::vector<uint16> units = FatTest::Utf16(item.name);
		std::vector<uint16> upCased(units.size());
		for (std::size_t index = 0; index < units.size(); index++) {
			upCased[index] = UpCaseOf(units[index]);
		}

		std::size_t nameEntries = (units.size() + 14) / 15;
		std::vector<uint8> set(32 * (2 + nameEntries), 0);
		set[0] = 0x85;
		set[1] = static_cast<uint8>(1 + nameEntries);
		Put(set, 4, record.directory ? 0x10 : 0x20, 2);
		Put(set, 12, Timestamp, 4);

		set[32] = 0xC0;
		set[33] = static_cast<uint8>(0x01 | (record.noFatChain ? 0x02 : 0));
		set[35] = static_cast<uint8>(units.size());
		Put(set, 36, NameHashOf(upCased), 2);
		Put(set, 40, record.validLength, 8);
		Put(set, 52, record.firstCluster, 4);
		Put(set, 56, record.dataLength, 8);

		for (std::size_t entry = 0; entry < nameEntries; entry++) {
			std::size_t at = 64 + entry * 32;
			set[at] = 0xC1;
			for (std::size_t unit = 0; unit < 15; unit++) {
				std::size_t index = entry * 15 + unit;
				Put(set, at + 2 + unit * 2, index < units.size() ? units[index] : 0, 2);
			}
		}

		Put(set, 2, SetChecksumOf(set), 2);
		return set;
	}


	void WriteBitmap(const std::vector<uint32>& chain) {
		std::vector<uint8> bitmap(static_cast<std::size_t>((layout.clusterCount + 7) / 8), 0);
		for (std::size_t cluster = FirstClusterNumber; cluster < used.size(); cluster++) {
			if (used[cluster]) {
				std::size_t index = cluster - FirstClusterNumber;
				bitmap[index / 8] = static_cast<uint8>(bitmap[index / 8] | (1U << (index % 8)));
			}
		}

		WriteChain(chain);
		WriteClusters(chain, bitmap);
	}


	// The main boot region: the main boot sector (section 3.1), the extended boot sectors with their signature (3.2), the OEM and
	// reserved sectors, and the checksum sector that repeats the boot checksum (3.4). The backup region after it is a copy.
	void WriteBoot() {
		const std::size_t sectorBytes = layout.sectorBytes;
		for (std::size_t sector = 1; sector <= 8; sector++) {
			Put(bytes, sector * sectorBytes + sectorBytes - 4, 0xAA550000U, 4);
		}

		const char name[8] = {'E', 'X', 'F', 'A', 'T', ' ', ' ', ' '};
		bytes[0] = 0xEB;
		bytes[1] = 0x76;
		bytes[2] = 0x90;
		for (std::size_t index = 0; index < 8; index++) {
			bytes[3 + index] = static_cast<uint8>(name[index]);
		}

		Put(bytes, 72, layout.volumeLength, 8);
		Put(bytes, 80, layout.fatOffsetBytes >> shift, 4);
		Put(bytes, 84, layout.fatSectors, 4);
		Put(bytes, 88, layout.heapOffsetBytes >> shift, 4);
		Put(bytes, 92, layout.clusterCount, 4);
		Put(bytes, 96, layout.rootFirstCluster, 4);
		Put(bytes, 100, 0x12345678U, 4);
		Put(bytes, 104, 0x0100, 2);
		Put(bytes, 106, 0, 2);
		bytes[108] = static_cast<uint8>(shift);
		bytes[109] = static_cast<uint8>(layout.sectorsPerClusterShift);
		bytes[110] = 1;
		bytes[111] = 0x80;
		bytes[112] = 0xFF;
		for (std::size_t index = 120; index < 510; index++) {
			bytes[index] = 0xF4;
		}

		Put(bytes, 510, 0xAA55, 2);

		uint32 checksum = 0;
		for (std::size_t index = 0; index < sectorBytes * 11; index++) {
			if (index == 106 || index == 107 || index == 112) {
				continue;
			}

			checksum = ((checksum & 1) != 0 ? 0x80000000U : 0U) + (checksum >> 1) + bytes[index];
		}

		for (std::size_t offset = sectorBytes * 11; offset < sectorBytes * 12; offset += 4) {
			Put(bytes, offset, checksum, 4);
		}

		std::copy_n(bytes.begin(), static_cast<std::ptrdiff_t>(sectorBytes * 12), bytes.begin() + static_cast<std::ptrdiff_t>(sectorBytes * 12));
	}


	// Writes value as little-endian bytes of the given size at an offset of the target.
	static void Put(std::vector<uint8>& target, std::size_t at, uint64 value, uint32 size) {
		for (uint32 part = 0; part < size; part++) {
			target[at + part] = static_cast<uint8>(value >> (8 * part));
		}
	}


	Layout layout;
	uint32 shift = 9;
	uint32 upCaseChecksum = 0;
	std::vector<bool> used;
	std::vector<uint8> bytes;
	std::vector<Placed> placed;
};
}
