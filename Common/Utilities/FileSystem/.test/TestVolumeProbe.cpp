#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Utilities/Data/ByteOrderCodec.h>
#include <Utilities/FileSystem/Fat12ImageBuilder.h>
#include <Utilities/FileSystem/Volume/ExFatBootSectorProbe.h>
#include <Utilities/FileSystem/Volume/FatBootSectorProbe.h>
#include <Utilities/FileSystem/Volume/VolumeProbe.h>
#include <Utilities/FileSystem/Volume/VolumeType.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <span>
#include <vector>


// Host tests of the file system probe. Each test writes the first sector of a volume with the boot-sector layout of its source,
// and checks the type the probe list returns. The boundary cluster counts are the ones of the FAT type determination
// (fatgen103, "FAT Type Determination"): 4085 and 65525, with the lower count on the lower type.


namespace {


int failureCount = 0;


void ExpectStatus(ResultStatus actual, ResultStatus expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestVolumeProbe.cpp:%d: %s is %u, expected %u\n", line, expression, static_cast<unsigned>(actual), static_cast<unsigned>(expected));
	}
}


void ExpectType(FileSystemType actual, FileSystemType expected, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestVolumeProbe.cpp:%d: the type is %u, expected %u\n", line, static_cast<unsigned>(actual), static_cast<unsigned>(expected));
	}
}


#define VP_STATUS(actual, expected) ExpectStatus(actual, expected, #actual, __LINE__)
#define VP_TYPE(actual, expected) ExpectType(actual, expected, __LINE__)


using FatProbe = VolumeProbe<FatBootSectorProbe>;
using AllProbes = VolumeProbe<FatBootSectorProbe, ExFatBootSectorProbe>;


// A volume of whole blocks whose block 0 is held in the object. The block count is large enough for a boot sector that describes
// a volume larger than the storage, because the probe reads only block 0; a read of any other block is refused, so a probe that
// reads further fails the test.
class VolumeSource : public IBlockDevice {
private:
	uint32 blockSize;
	uint32 blockCount;
	std::vector<uint8> sector;
	bool present = true;


public:
	VolumeSource(uint32 size, uint32 count) : blockSize(size), blockCount(count), sector(size, 0) {
	}


	uint32 GetBlockSize() const override {
		return blockSize;
	}


	uint32 GetBlockCount() const override {
		return blockCount;
	}


	ResultStatus Read(uint32 firstBlock, std::span<uint8> data) override {
		ResultStatus status = CheckRange(blockSize, blockCount, firstBlock, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		if (!present) {
			return ResultStatus::notExist;
		}

		if (firstBlock != 0 || data.size() != blockSize) {
			return ResultStatus::notSupported;
		}

		std::copy(sector.begin(), sector.end(), data.begin());
		return ResultStatus::ok;
	}


	ResultStatus Write(uint32 firstBlock, std::span<const uint8> data) override {
		(void)firstBlock;
		(void)data;
		return ResultStatus::notSupported;
	}


	ResultStatus Sync() override {
		return ResultStatus::ok;
	}


	ResultStatus IsReadOnly() override {
		return ResultStatus::ok;
	}


	ResultStatus IsPresent() override {
		return present ? ResultStatus::ok : ResultStatus::notExist;
	}


	void SetPresent(bool value) {
		present = value;
	}


	std::span<uint8> Sector() {
		return std::span<uint8>(sector);
	}
};


void Put16(std::span<uint8> bytes, std::size_t offset, uint16 value) {
	ByteOrderCodec::Put<uint16, ByteOrder::little>(bytes, offset, value);
}


void Put32(std::span<uint8> bytes, std::size_t offset, uint32 value) {
	ByteOrderCodec::Put<uint32, ByteOrder::little>(bytes, offset, value);
}


void Put64(std::span<uint8> bytes, std::size_t offset, uint64 value) {
	ByteOrderCodec::Put<uint64, ByteOrder::little>(bytes, offset, value);
}


// The BPB fields of fatgen103, "Boot Sector and BPB": bytes per sector at 11, sectors per cluster at 13, reserved sectors at 14,
// the FAT count at 16, the root entry count at 17, the 16-bit sector count at 19, the FAT size at 22, the 32-bit sector count at
// 32 and the FAT32 size at 36.
struct FatBpb {
	uint32 bytesPerSector = 512;
	uint32 sectorsPerCluster = 1;
	uint32 reservedSectors = 1;
	uint32 fatCount = 1;
	uint32 rootEntries = 512;
	uint32 totalSectors = 0;
	uint32 fatSize16 = 0;
	uint32 fatSize32 = 0;
	bool fat32 = false;
	const char* typeName = "FAT12   ";
};


// The smallest FAT that covers clusterCount + 2 entries, and the sector count that leaves exactly clusterCount clusters in the data
// region, so the BPB reproduces the requested type boundary.
FatBpb MakeBpb(FileSystemType type, uint32 clusterCount, uint32 bytesPerSector = 512) {
	FatBpb bpb;
	bpb.bytesPerSector = bytesPerSector;
	bpb.fat32 = type == FileSystemType::fat32;
	bpb.reservedSectors = bpb.fat32 ? 32 : 1;
	bpb.fatCount = bpb.fat32 ? 2 : 1;
	bpb.rootEntries = bpb.fat32 ? 0 : 512;
	bpb.typeName = type == FileSystemType::fat12 ? "FAT12   " : type == FileSystemType::fat16 ? "FAT16   " : "FAT32   ";

	uint32 bits = type == FileSystemType::fat12 ? 12 : type == FileSystemType::fat16 ? 16 : 32;
	uint64 fatBits = (static_cast<uint64>(clusterCount) + 2) * bits;
	uint64 fatBytes = (fatBits + 7) / 8;
	uint32 fatSectors = static_cast<uint32>((fatBytes + bytesPerSector - 1) / bytesPerSector);
	uint64 rootDirSectors = (static_cast<uint64>(bpb.rootEntries) * 32 + bytesPerSector - 1) / bytesPerSector;
	uint64 totalSectors = bpb.reservedSectors + static_cast<uint64>(bpb.fatCount) * fatSectors + rootDirSectors + static_cast<uint64>(clusterCount) * bpb.sectorsPerCluster;

	bpb.totalSectors = static_cast<uint32>(totalSectors);
	if (bpb.fat32) {
		bpb.fatSize32 = fatSectors;
	} else {
		bpb.fatSize16 = fatSectors;
	}

	return bpb;
}


// Writes the boot sector of a FAT12, FAT16 or FAT32 volume (fatgen103, "Boot Sector and BPB"), including the signature at byte
// 510 that the probe checks.
void WriteFatBootSector(std::span<uint8> sector, const FatBpb& bpb) {
	std::fill(sector.begin(), sector.end(), 0);
	sector[0] = 0xEB;
	sector[1] = 0x3C;
	sector[2] = 0x90;
	const char oem[8] = {'M', 'S', 'W', 'I', 'N', '4', '.', '1'};
	std::copy_n(oem, 8, sector.begin() + 3);

	Put16(sector, 11, static_cast<uint16>(bpb.bytesPerSector));
	sector[13] = static_cast<uint8>(bpb.sectorsPerCluster);
	Put16(sector, 14, static_cast<uint16>(bpb.reservedSectors));
	sector[16] = static_cast<uint8>(bpb.fatCount);
	Put16(sector, 17, static_cast<uint16>(bpb.rootEntries));
	sector[21] = 0xF8;

	if (bpb.fat32) {
		Put16(sector, 19, 0);
		Put16(sector, 22, 0);
		Put32(sector, 32, bpb.totalSectors);
		Put32(sector, 36, bpb.fatSize32);
		sector[66] = 0x29;
		const char type[8] = {'F', 'A', 'T', '3', '2', ' ', ' ', ' '};
		std::copy_n(type, 8, sector.begin() + 82);
	} else {
		if (bpb.totalSectors <= 0xFFFF) {
			Put16(sector, 19, static_cast<uint16>(bpb.totalSectors));
			Put32(sector, 32, 0);
		} else {
			Put16(sector, 19, 0);
			Put32(sector, 32, bpb.totalSectors);
		}

		Put16(sector, 22, static_cast<uint16>(bpb.fatSize16));
		sector[38] = 0x29;
		std::copy_n(bpb.typeName, 8, sector.begin() + 54);
	}

	sector[510] = 0x55;
	sector[511] = 0xAA;
}


// The block count of a medium that holds the described volume with room to spare.
uint32 BlocksFor(const FatBpb& bpb, uint32 blockSize) {
	uint64 volumeBytes = static_cast<uint64>(bpb.totalSectors) * bpb.bytesPerSector;
	return static_cast<uint32>((volumeBytes + blockSize - 1) / blockSize + 8);
}


FileSystemType ProbeVolume(VolumeSource& volume, ResultStatus& status) {
	std::array<uint8, 4096> scratch{};
	FileSystemType type = FileSystemType::unknown;
	status = AllProbes::Probe(volume, scratch, type);
	return type;
}


// The FAT12 volume of the builder, which has 118 clusters, well below the FAT12 limit of 4084.
using Fat12TestImage = Fat12Image<+[] {
	return Fat12ImageBuilder()
		.Sectors(128)
		.VolumeLabel("TEST")
		.File("A.TXT", "hello");
}>;


void TestFat12Image() {
	VolumeSource volume(512, 136);
	std::copy_n(Fat12TestImage::Bytes.begin(), 512, volume.Sector().begin());

	ResultStatus status = ResultStatus::ok;
	FileSystemType type = ProbeVolume(volume, status);
	VP_STATUS(status, ResultStatus::ok);
	VP_TYPE(type, FileSystemType::fat12);
}


void TestFatTypeBoundaries() {
	const FileSystemType types[4] = {FileSystemType::fat12, FileSystemType::fat16, FileSystemType::fat16, FileSystemType::fat32};
	const uint32 counts[4] = {4084, 4085, 65524, 65525};

	for (uint32 index = 0; index < 4; index++) {
		FatBpb bpb = MakeBpb(types[index], counts[index]);
		VolumeSource volume(512, BlocksFor(bpb, 512));
		WriteFatBootSector(volume.Sector(), bpb);

		ResultStatus status = ResultStatus::ok;
		FileSystemType type = ProbeVolume(volume, status);
		VP_STATUS(status, ResultStatus::ok);
		VP_TYPE(type, types[index]);
	}
}


void TestFatTypeNameDoesNotDecide() {
	FatBpb bpb = MakeBpb(FileSystemType::fat12, 4084);
	bpb.typeName = "FAT32   ";
	VolumeSource volume(512, BlocksFor(bpb, 512));
	WriteFatBootSector(volume.Sector(), bpb);

	ResultStatus status = ResultStatus::ok;
	FileSystemType type = ProbeVolume(volume, status);
	VP_STATUS(status, ResultStatus::ok);
	VP_TYPE(type, FileSystemType::fat12);
}


void TestFatSmallFatRefused() {
	FatBpb bpb = MakeBpb(FileSystemType::fat12, 4084);
	bpb.fatSize16 = 1;
	bpb.totalSectors = 1 + 1 + 32 + 4084;
	VolumeSource volume(512, BlocksFor(bpb, 512));
	WriteFatBootSector(volume.Sector(), bpb);

	ResultStatus status = ResultStatus::ok;
	FileSystemType type = ProbeVolume(volume, status);
	VP_STATUS(status, ResultStatus::ok);
	VP_TYPE(type, FileSystemType::unknown);
}


void TestFatBadSignature() {
	FatBpb bpb = MakeBpb(FileSystemType::fat16, 4085);
	VolumeSource volume(512, BlocksFor(bpb, 512));
	WriteFatBootSector(volume.Sector(), bpb);
	volume.Sector()[510] = 0;
	volume.Sector()[511] = 0;

	ResultStatus status = ResultStatus::ok;
	FileSystemType type = ProbeVolume(volume, status);
	VP_STATUS(status, ResultStatus::ok);
	VP_TYPE(type, FileSystemType::unknown);
}


void TestFatBeyondMedium() {
	FatBpb bpb = MakeBpb(FileSystemType::fat16, 4085);
	VolumeSource volume(512, 100);
	WriteFatBootSector(volume.Sector(), bpb);

	ResultStatus status = ResultStatus::ok;
	FileSystemType type = ProbeVolume(volume, status);
	VP_STATUS(status, ResultStatus::ok);
	VP_TYPE(type, FileSystemType::unknown);
}


void TestSector4096Fat() {
	FatBpb bpb = MakeBpb(FileSystemType::fat16, 4085, 4096);
	VolumeSource volume(4096, BlocksFor(bpb, 4096));
	WriteFatBootSector(volume.Sector(), bpb);

	ResultStatus status = ResultStatus::ok;
	FileSystemType type = ProbeVolume(volume, status);
	VP_STATUS(status, ResultStatus::ok);
	VP_TYPE(type, FileSystemType::fat16);
}


// The main boot sector of exFAT (Microsoft exFAT specification, 3.1): JumpBoot EB 76 90 at 0, FileSystemName "EXFAT   " at 3,
// MustBeZero at 11 to 63, VolumeLength at 72, BytesPerSectorShift at 108, SectorsPerClusterShift at 109, NumberOfFats at 110,
// and BootSignature AA55 at 510.
void WriteExFatBootSector(std::span<uint8> sector, uint64 volumeLength) {
	std::fill(sector.begin(), sector.end(), 0);
	sector[0] = 0xEB;
	sector[1] = 0x76;
	sector[2] = 0x90;
	const char name[8] = {'E', 'X', 'F', 'A', 'T', ' ', ' ', ' '};
	std::copy_n(name, 8, sector.begin() + 3);
	Put64(sector, 72, volumeLength);
	sector[108] = 9;
	sector[109] = 0;
	sector[110] = 1;
	sector[510] = 0x55;
	sector[511] = 0xAA;
}


void TestExFat() {
	VolumeSource volume(512, 2048);
	WriteExFatBootSector(volume.Sector(), 2000);

	ResultStatus status = ResultStatus::ok;
	FileSystemType type = ProbeVolume(volume, status);
	VP_STATUS(status, ResultStatus::ok);
	VP_TYPE(type, FileSystemType::exFat);
}


void TestExFatBadJump() {
	VolumeSource volume(512, 2048);
	WriteExFatBootSector(volume.Sector(), 2000);
	volume.Sector()[0] = 0xE9;

	ResultStatus status = ResultStatus::ok;
	FileSystemType type = ProbeVolume(volume, status);
	VP_STATUS(status, ResultStatus::ok);
	VP_TYPE(type, FileSystemType::unknown);
}


void TestExFatBadName() {
	VolumeSource volume(512, 2048);
	WriteExFatBootSector(volume.Sector(), 2000);
	volume.Sector()[3] = 'X';

	ResultStatus status = ResultStatus::ok;
	FileSystemType type = ProbeVolume(volume, status);
	VP_STATUS(status, ResultStatus::ok);
	VP_TYPE(type, FileSystemType::unknown);
}


void TestExFatBeyondMedium() {
	VolumeSource volume(512, 100);
	WriteExFatBootSector(volume.Sector(), 2000);

	ResultStatus status = ResultStatus::ok;
	FileSystemType type = ProbeVolume(volume, status);
	VP_STATUS(status, ResultStatus::ok);
	VP_TYPE(type, FileSystemType::unknown);
}


void TestUnknownSector() {
	VolumeSource volume(512, 64);

	ResultStatus status = ResultStatus::ok;
	FileSystemType type = ProbeVolume(volume, status);
	VP_STATUS(status, ResultStatus::ok);
	VP_TYPE(type, FileSystemType::unknown);
}


void TestFatProbeAloneOnExFat() {
	VolumeSource volume(512, 2048);
	WriteExFatBootSector(volume.Sector(), 2000);

	std::array<uint8, 4096> scratch{};
	FileSystemType type = FileSystemType::unknown;
	VP_STATUS(FatProbe::Probe(volume, scratch, type), ResultStatus::ok);
	VP_TYPE(type, FileSystemType::unknown);

	VP_STATUS(AllProbes::Probe(volume, scratch, type), ResultStatus::ok);
	VP_TYPE(type, FileSystemType::exFat);
}


void TestProbeReadError() {
	VolumeSource volume(512, 64);
	volume.SetPresent(false);

	std::array<uint8, 4096> scratch{};
	FileSystemType type = FileSystemType::unknown;
	VP_STATUS(AllProbes::Probe(volume, scratch, type), ResultStatus::notExist);
}


void TestProbeScratchTooSmall() {
	VolumeSource volume(512, 64);

	std::array<uint8, 256> scratch{};
	FileSystemType type = FileSystemType::unknown;
	VP_STATUS(AllProbes::Probe(volume, scratch, type), ResultStatus::invalidParameter);
}


void TestProbeBlockTooSmall() {
	VolumeSource volume(256, 64);

	std::array<uint8, 4096> scratch{};
	FileSystemType type = FileSystemType::unknown;
	VP_STATUS(AllProbes::Probe(volume, scratch, type), ResultStatus::notSupported);
}
}


int main() {
	TestFat12Image();
	TestFatTypeBoundaries();
	TestFatTypeNameDoesNotDecide();
	TestFatSmallFatRefused();
	TestFatBadSignature();
	TestFatBeyondMedium();
	TestSector4096Fat();
	TestExFat();
	TestExFatBadJump();
	TestExFatBadName();
	TestExFatBeyondMedium();
	TestUnknownSector();
	TestFatProbeAloneOnExFat();
	TestProbeReadError();
	TestProbeScratchTooSmall();
	TestProbeBlockTooSmall();

	if (failureCount != 0) {
		std::fprintf(stderr, "%d volume probe test(s) failed\n", failureCount);
		return 1;
	}

	std::printf("volume probe tests passed\n");
	return 0;
}
