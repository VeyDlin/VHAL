#pragma once
#include <Utilities/Data/ByteOrderCodec.h>
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/Volume/VolumeType.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>


// A FAT12, FAT16 or FAT32 volume built in memory for the tests. The builder writes the BPB, both FAT copies, the fixed root of
// FAT12/16 or the cluster root of FAT32, the directories and the file data, and it can write long-name entries with a good or a
// corrupted checksum. The test reads it with the module; the builder does not use the module.

namespace FatTest {


struct EntrySpec {
	std::string shortName;
	std::string longName;
	std::vector<uint8> data;
	bool directory = false;
	bool deleted = false;
	bool badLongNameChecksum = false;
	std::vector<EntrySpec> children;
};


// The BPB fields and the layout of the built volume.
struct Layout {
	FileSystemType type;
	uint32 bytesPerSector;
	uint32 sectorsPerCluster;
	uint32 reservedSectors;
	uint32 fatCount;
	uint32 rootEntries;
	uint32 fatSectors;
	uint32 rootDirSectors;
	uint32 totalSectors;
	uint32 clusterCount;
	uint32 firstDataSector;
	uint32 rootStart;
	uint32 rootCluster;
	uint32 clusterBytes;

	uint32 FatOffset() const {
		return reservedSectors * bytesPerSector;
	}


	uint32 MaxCluster() const {
		return clusterCount + 1;
	}


	uint32 RootSector() const {
		return rootStart;
	}


	uint32 DataSector(uint32 cluster, uint32 sectorInCluster) const {
		return firstDataSector + (cluster - 2) * sectorsPerCluster + sectorInCluster;
	}


	uint32 ClusterBytes() const {
		return clusterBytes;
	}
};


inline uint32 EntryBits(FileSystemType type) {
	return type == FileSystemType::fat12 ? 12 : type == FileSystemType::fat16 ? 16 : 32;
}


inline uint32 EndOfChain(FileSystemType type) {
	return type == FileSystemType::fat12 ? 0xFFF : type == FileSystemType::fat16 ? 0xFFFF : 0x0FFFFFFF;
}


inline Layout MakeLayout(uint32 typeValue, uint32 bytesPerSector, uint32 sectorsPerCluster, uint32 clusterCount) {
	FileSystemType type = static_cast<FileSystemType>(typeValue);
	Layout layout{};
	layout.type = type;
	layout.bytesPerSector = bytesPerSector;
	layout.sectorsPerCluster = sectorsPerCluster;
	layout.reservedSectors = type == FileSystemType::fat32 ? 32 : 1;
	layout.fatCount = 2;
	layout.rootEntries = type == FileSystemType::fat32 ? 0 : 512;
	layout.rootDirSectors = type == FileSystemType::fat32 ? 0 : (layout.rootEntries * 32 + bytesPerSector - 1) / bytesPerSector;
	layout.rootCluster = type == FileSystemType::fat32 ? 2 : 0;

	uint32 bits = EntryBits(type);
	uint64 fatBits = (static_cast<uint64>(clusterCount) + 2) * bits;
	uint64 fatBytes = (fatBits + 7) / 8;
	layout.fatSectors = static_cast<uint32>((fatBytes + bytesPerSector - 1) / bytesPerSector);
	layout.totalSectors = layout.reservedSectors + layout.fatCount * layout.fatSectors + layout.rootDirSectors + clusterCount * sectorsPerCluster;
	layout.clusterBytes = bytesPerSector * sectorsPerCluster;
	layout.firstDataSector = layout.reservedSectors + layout.fatCount * layout.fatSectors + layout.rootDirSectors;
	layout.clusterCount = clusterCount;
	layout.rootStart = layout.reservedSectors + layout.fatCount * layout.fatSectors;
	return layout;
}


inline void Put16(std::vector<uint8>& bytes, std::size_t offset, uint16 value) {
	ByteOrderCodec::Put<uint16, ByteOrder::little>(bytes, offset, value);
}


inline void Put32(std::vector<uint8>& bytes, std::size_t offset, uint32 value) {
	ByteOrderCodec::Put<uint32, ByteOrder::little>(bytes, offset, value);
}


inline std::array<uint8, 11> ShortName(std::string_view name) {
	std::array<uint8, 11> result{};
	result.fill(' ');
	std::size_t dot = name.find('.');
	std::string_view base = dot == std::string_view::npos ? name : name.substr(0, dot);
	std::string_view extension = dot == std::string_view::npos ? std::string_view() : name.substr(dot + 1);

	for (std::size_t index = 0; index < base.size() && index < 8; index++) {
		char value = base[index];
		result[index] = static_cast<uint8>(value >= 'a' && value <= 'z' ? value - 'a' + 'A' : value);
	}

	for (std::size_t index = 0; index < extension.size() && index < 3; index++) {
		char value = extension[index];
		result[8 + index] = static_cast<uint8>(value >= 'a' && value <= 'z' ? value - 'a' + 'A' : value);
	}

	return result;
}


inline uint8 LongNameChecksum(const std::array<uint8, 11>& name) {
	uint8 sum = 0;
	for (uint8 value : name) {
		sum = static_cast<uint8>(((sum & 1) << 7) + (sum >> 1) + value);
	}

	return sum;
}


// The UTF-16 units of a name, without a terminator.
inline std::vector<uint16> Utf16(std::string_view text) {
	std::vector<uint16> units;
	for (std::size_t index = 0; index < text.size();) {
		uint8 first = static_cast<uint8>(text[index]);
		uint32 code = 0;
		std::size_t length = 0;
		if (first < 0x80) {
			code = first;
			length = 1;
		} else if ((first & 0xE0) == 0xC0) {
			code = first & 0x1F;
			length = 2;
		} else if ((first & 0xF0) == 0xE0) {
			code = first & 0x0F;
			length = 3;
		} else {
			code = first & 0x07;
			length = 4;
		}

		if (index + length > text.size()) {
			throw std::runtime_error("FatTest: a broken UTF-8 name");
		}

		for (std::size_t part = 1; part < length; part++) {
			code = (code << 6) | (static_cast<uint8>(text[index + part]) & 0x3F);
		}

		index += length;
		if (code < 0x10000) {
			units.push_back(static_cast<uint16>(code));
		} else {
			code -= 0x10000;
			units.push_back(static_cast<uint16>(0xD800 + (code >> 10)));
			units.push_back(static_cast<uint16>(0xDC00 + (code & 0x3FF)));
		}
	}

	return units;
}


class Image {
public:
	Image(FileSystemType type, uint32 bytesPerSector, uint32 sectorsPerCluster, uint32 clusterCount)
		: layout(MakeLayout(static_cast<uint32>(type), bytesPerSector, sectorsPerCluster, clusterCount)),
		  bytes(static_cast<std::size_t>(layout.totalSectors) * layout.bytesPerSector, 0),
		  nextCluster(layout.rootCluster == 0 ? 2 : 3) {
		WriteBootSector();
		SetFat(0, layout.type == FileSystemType::fat12 ? 0xFF8 : layout.type == FileSystemType::fat16 ? 0xFFF8 : 0x0FFFFFF8);
		SetFat(1, EndOfChain(layout.type));
		if (layout.type == FileSystemType::fat32) {
			SetFat(layout.rootCluster, EndOfChain(layout.type));
		}
	}


	const Layout& GetLayout() const {
		return layout;
	}


	std::vector<uint8>& Bytes() {
		return bytes;
	}


	// Builds the volume from the root entries. Must be called once, before Bytes() is read by a test.
	void Build(std::vector<EntrySpec> rootEntries) {
		std::vector<uint8> root;
		root.resize(layout.type == FileSystemType::fat32 ? layout.clusterBytes : layout.rootDirSectors * layout.bytesPerSector, 0);
		uint32 slot = 0;

		WriteEntries(root, slot, rootEntries, layout.rootCluster == 0 ? 0 : layout.rootCluster);
		if (layout.type == FileSystemType::fat32) {
			WriteCluster(layout.rootCluster, root);
		} else {
			std::copy(root.begin(), root.end(), bytes.begin() + static_cast<std::ptrdiff_t>(layout.rootStart * layout.bytesPerSector));
		}
	}


private:
	Layout layout;
	std::vector<uint8> bytes;
	uint32 nextCluster;


	void WriteBootSector() {
		uint8 jump[3] = {0xEB, 0x3C, 0x90};
		std::copy_n(jump, 3, bytes.begin());
		const char oem[8] = {'M', 'S', 'W', 'I', 'N', '4', '.', '1'};
		std::copy_n(oem, 8, bytes.begin() + 3);
		Put16(bytes, 11, static_cast<uint16>(layout.bytesPerSector));
		bytes[13] = static_cast<uint8>(layout.sectorsPerCluster);
		Put16(bytes, 14, static_cast<uint16>(layout.reservedSectors));
		bytes[16] = static_cast<uint8>(layout.fatCount);
		Put16(bytes, 17, static_cast<uint16>(layout.rootEntries));
		bytes[21] = 0xF8;
		if (layout.totalSectors <= 0xFFFF) {
			Put16(bytes, 19, static_cast<uint16>(layout.totalSectors));
			Put32(bytes, 32, 0);
		} else {
			Put16(bytes, 19, 0);
			Put32(bytes, 32, layout.totalSectors);
		}

		if (layout.type == FileSystemType::fat32) {
			Put16(bytes, 22, 0);
			Put32(bytes, 36, layout.fatSectors);
			Put16(bytes, 40, 0);
			Put16(bytes, 42, 0);
			Put32(bytes, 44, layout.rootCluster);
			Put16(bytes, 48, 1);
			Put16(bytes, 50, 6);
			bytes[66] = 0x29;
			Put32(bytes, 67, 0x12345678);
			const char label[11] = {'T', 'E', 'S', 'T', ' ', ' ', ' ', ' ', ' ', ' ', ' '};
			std::copy_n(label, 11, bytes.begin() + 71);
			const char typeName[8] = {'F', 'A', 'T', '3', '2', ' ', ' ', ' '};
			std::copy_n(typeName, 8, bytes.begin() + 82);
		} else {
			Put16(bytes, 22, static_cast<uint16>(layout.fatSectors));
			bytes[38] = 0x29;
			Put32(bytes, 39, 0x12345678);
			const char label[11] = {'T', 'E', 'S', 'T', ' ', ' ', ' ', ' ', ' ', ' ', ' '};
			std::copy_n(label, 11, bytes.begin() + 43);
			const char typeName[8] = {'F', 'A', 'T', '1', '6', ' ', ' ', ' '};
			std::copy_n(typeName, 8, bytes.begin() + 54);
			if (layout.type == FileSystemType::fat12) {
				std::copy_n("FAT12   ", 8, bytes.begin() + 54);
			}
		}

		bytes[510] = 0x55;
		bytes[511] = 0xAA;
	}


	// The FAT entry of cluster in both copies.
	void SetFat(uint32 cluster, uint32 value) {
		uint32 mask = layout.type == FileSystemType::fat12 ? 0xFFF : layout.type == FileSystemType::fat16 ? 0xFFFF : 0x0FFFFFFF;

		for (uint32 copy = 0; copy < layout.fatCount; copy++) {
			std::size_t base = static_cast<std::size_t>(layout.FatOffset()) + static_cast<std::size_t>(copy) * layout.fatSectors * layout.bytesPerSector;
			if (layout.type == FileSystemType::fat12) {
				std::size_t offset = base + cluster + cluster / 2;
				uint16 pair = static_cast<uint16>(bytes[offset] | (static_cast<uint16>(bytes[offset + 1]) << 8));
				if ((cluster & 1) != 0) {
					pair = static_cast<uint16>((pair & 0x000F) | ((value & mask) << 4));
				} else {
					pair = static_cast<uint16>((pair & 0xF000) | (value & mask));
				}

				bytes[offset] = static_cast<uint8>(pair & 0xFF);
				bytes[offset + 1] = static_cast<uint8>(pair >> 8);
			} else if (layout.type == FileSystemType::fat16) {
				Put16(bytes, base + static_cast<std::size_t>(cluster) * 2, static_cast<uint16>(value & mask));
			} else {
				Put32(bytes, base + static_cast<std::size_t>(cluster) * 4, value & mask);
			}
		}
	}


	void WriteCluster(uint32 cluster, std::span<const uint8> data) {
		std::size_t offset = static_cast<std::size_t>(layout.firstDataSector + (cluster - 2) * layout.sectorsPerCluster) * layout.bytesPerSector;
		std::size_t count = std::min<std::size_t>(data.size(), layout.clusterBytes);
		std::copy_n(data.begin(), count, bytes.begin() + static_cast<std::ptrdiff_t>(offset));
	}


	// Allocates clusters for data and returns the first. The data is written at the start of the chain.
	uint32 WriteFileData(std::span<const uint8> data) {
		if (data.empty()) {
			return 0;
		}

		uint32 count = static_cast<uint32>((data.size() + layout.clusterBytes - 1) / layout.clusterBytes);
		if (nextCluster + count > layout.clusterCount + 1) {
			throw std::runtime_error("FatTest: the image is full");
		}

		uint32 first = nextCluster;
		for (uint32 index = 0; index < count; index++) {
			SetFat(first + index, index + 1 == count ? EndOfChain(layout.type) : first + index + 1);
		}

		std::size_t written = 0;
		for (uint32 index = 0; index < count; index++) {
			std::size_t countHere = std::min<std::size_t>(layout.clusterBytes, data.size() - written);
			WriteCluster(first + index, data.subspan(written, countHere));
			written += countHere;
		}

		nextCluster += count;
		return first;
	}


	void WriteShortEntry(std::vector<uint8>& directory, uint32 slot, const std::array<uint8, 11>& name, uint8 attributes, uint32 firstCluster, uint32 size, bool deleted) {
		std::size_t offset = static_cast<std::size_t>(slot) * 32;
		if (deleted) {
			directory[offset] = 0xE5;
		} else {
			std::copy_n(name.begin(), 11, directory.begin() + static_cast<std::ptrdiff_t>(offset));
		}

		directory[offset + 11] = attributes;
		Put16(directory, offset + 14, 0);
		Put16(directory, offset + 16, 0x5021);
		Put16(directory, offset + 22, 0);
		Put16(directory, offset + 24, 0x5021);
		Put16(directory, offset + 20, static_cast<uint16>(firstCluster >> 16));
		Put16(directory, offset + 26, static_cast<uint16>(firstCluster & 0xFFFF));
		Put32(directory, offset + 28, size);
	}


	void WriteLongName(std::vector<uint8>& directory, uint32& slot, const std::array<uint8, 11>& shortName, std::string_view longName, bool badChecksum) {
		std::vector<uint16> units = Utf16(longName);
		if (units.empty() || units.size() > 255) {
			throw std::runtime_error("FatTest: the long name is empty or too long");
		}

		uint32 entryCount = static_cast<uint32>((units.size() + 12) / 13);
		uint8 checksum = LongNameChecksum(shortName);
		if (badChecksum) {
			checksum = static_cast<uint8>(checksum ^ 0x01);
		}

		// The entries are stored in descending sequence order, the last one with the 0x40 flag.
		for (uint32 sequence = entryCount; sequence >= 1; sequence--) {
			std::size_t offset = static_cast<std::size_t>(slot) * 32;
			directory[offset] = static_cast<uint8>(sequence | (sequence == entryCount ? 0x40 : 0x00));
			directory[offset + 11] = 0x0F;
			directory[offset + 12] = 0;
			directory[offset + 13] = checksum;
			Put16(directory, offset + 26, 0);

			std::array<uint16, 13> characters{};
			characters.fill(0xFFFF);
			for (uint32 index = 0; index < 13; index++) {
				uint32 unitIndex = (sequence - 1) * 13 + index;
				characters[index] = unitIndex < units.size() ? units[unitIndex] : static_cast<uint16>(unitIndex == units.size() ? 0x0000 : 0xFFFF);
			}

			Put16(directory, offset + 1, characters[0]);
			Put16(directory, offset + 3, characters[1]);
			Put16(directory, offset + 5, characters[2]);
			Put16(directory, offset + 7, characters[3]);
			Put16(directory, offset + 9, characters[4]);
			Put16(directory, offset + 14, characters[5]);
			Put16(directory, offset + 16, characters[6]);
			Put16(directory, offset + 18, characters[7]);
			Put16(directory, offset + 20, characters[8]);
			Put16(directory, offset + 22, characters[9]);
			Put16(directory, offset + 24, characters[10]);
			Put16(directory, offset + 28, characters[11]);
			Put16(directory, offset + 30, characters[12]);
			slot++;
		}
	}


	// Writes one directory's entries. The dot entries take the first two slots of a cluster directory; the parent cluster is
	// the one in the dot-dot entry.
	uint32 WriteDirectory(EntrySpec spec, uint32 parentCluster) {
		if (nextCluster > layout.clusterCount + 1) {
			throw std::runtime_error("FatTest: the image is full");
		}

		uint32 cluster = nextCluster;
		nextCluster++;
		SetFat(cluster, EndOfChain(layout.type));

		std::vector<uint8> directory(layout.clusterBytes, 0);
		WriteShortEntry(directory, 0, {'.', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' '}, 0x10, cluster, 0, false);
		WriteShortEntry(directory, 1, {'.', '.', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' '}, 0x10, parentCluster, 0, false);
		WriteEntries(directory, 2, spec.children, cluster);
		WriteCluster(cluster, directory);
		return cluster;
	}


	void WriteEntries(std::vector<uint8>& directory, uint32 slot, std::vector<EntrySpec>& entries, uint32 parentCluster) {
		for (EntrySpec& spec : entries) {
			if (spec.directory) {
				uint32 childCluster = WriteDirectory(spec, parentCluster);
				std::array<uint8, 11> shortName = ShortName(spec.shortName);
				if (!spec.longName.empty()) {
					WriteLongName(directory, slot, shortName, spec.longName, spec.badLongNameChecksum);
				}

				WriteShortEntry(directory, slot, shortName, 0x10, childCluster, 0, spec.deleted);
				slot++;
			} else {
				uint32 firstCluster = WriteFileData(spec.data);
				std::array<uint8, 11> shortName = ShortName(spec.shortName);
				if (!spec.longName.empty()) {
					WriteLongName(directory, slot, shortName, spec.longName, spec.badLongNameChecksum);
				}

				WriteShortEntry(directory, slot, shortName, 0x20, firstCluster, static_cast<uint32>(spec.data.size()), spec.deleted);
				slot++;
			}
		}
	}
};
}
