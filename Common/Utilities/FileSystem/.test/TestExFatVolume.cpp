#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/Contract/FileSystemTypes.h>
#include <Utilities/FileSystem/Contract/Volume.h>
#include <Utilities/FileSystem/ExFat/ExFatFileSystem.h>
#include <Utilities/FileSystem/Fat/FatFileSystem.h>
#include <Utilities/FileSystem/Volume/ExFatBootSectorProbe.h>
#include <Utilities/FileSystem/Volume/FatBootSectorProbe.h>
#include <Utilities/FileSystem/Volume/VolumeProbe.h>
#include <Utilities/FileSystem/Volume/VolumeType.h>
#include <Utilities/Result/ResultStatus.h>
#include "ExFatImage.h"
#include "FatImage.h"
#include "FatTestDisk.h"
#include <array>
#include <cstdio>
#include <vector>


// The volume layer with exFAT in the module list: the probe tells an exFAT volume from a FAT one, and Volume over a FAT module and
// an exFAT module mounts each image with the module that recognizes it, and reads a file through the mounted interface.


namespace {


using ExFatModule = ExFatFileSystem<512, 4, 2, 128, 256>;
using FatModule = FatFileSystem<512, 4, 2, 128, 256, true>;
using Mounted = Volume<FatModule, ExFatModule>;
using Probes = VolumeProbe<FatBootSectorProbe, ExFatBootSectorProbe>;


int failureCount = 0;


void ExpectStatus(ResultStatus actual, ResultStatus expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestExFatVolume.cpp:%d: %s is %u, expected %u\n", line, expression, static_cast<unsigned>(actual), static_cast<unsigned>(expected));
	}
}


void ExpectTrue(bool actual, const char* expression, int line) {
	if (!actual) {
		failureCount++;
		std::fprintf(stderr, "TestExFatVolume.cpp:%d: %s is false\n", line, expression);
	}
}


#define EX_STATUS(actual, expected) ExpectStatus(actual, expected, #actual, __LINE__)
#define EX_TRUE(actual) ExpectTrue(actual, #actual, __LINE__)


ExFatTest::Image MakeExFat() {
	ExFatTest::Image image(9, 0, 600);
	ExFatTest::EntrySpec readme;
	readme.name = "README.TXT";
	readme.data = std::vector<uint8>{'h', 'i'};
	image.Build(std::vector<ExFatTest::EntrySpec>{readme});
	return image;
}


FatTest::Image MakeFat() {
	FatTest::Image image(FileSystemType::fat12, 512, 1, 1000);
	FatTest::EntrySpec readme;
	readme.shortName = "README.TXT";
	readme.data = std::vector<uint8>{'h', 'i'};
	image.Build(std::vector<FatTest::EntrySpec>{readme});
	return image;
}


void TestProbeTellsTheTwoApart() {
	ExFatTest::Image exfat = MakeExFat();
	FatTest::Disk exfatDisk(512, exfat.Bytes());
	std::array<uint8, 4096> scratch{};
	FileSystemType type = FileSystemType::unknown;
	EX_STATUS(Probes::Probe(exfatDisk, scratch, type), ResultStatus::ok);
	EX_TRUE(type == FileSystemType::exFat);

	FatTest::Image fat = MakeFat();
	FatTest::Disk fatDisk(512, fat.Bytes());
	type = FileSystemType::unknown;
	EX_STATUS(Probes::Probe(fatDisk, scratch, type), ResultStatus::ok);
	EX_TRUE(type == FileSystemType::fat12);
}


void TestVolumeMountsEachImage() {
	ExFatTest::Image exfat = MakeExFat();
	FatTest::Disk exfatDisk(512, exfat.Bytes());
	Mounted exfatVolume;
	EX_STATUS(exfatVolume.Mount(exfatDisk), ResultStatus::ok);
	EX_TRUE(exfatVolume.Interface().Type() == FileSystemType::exFat);

	FileHandle handle;
	EX_STATUS(exfatVolume.Interface().Open("/README.TXT", OpenMode::read, handle), ResultStatus::ok);
	std::array<uint8, 8> buffer{};
	std::size_t count = 0;
	EX_STATUS(exfatVolume.Interface().Read(handle, buffer, count), ResultStatus::ok);
	EX_TRUE(count == 2 && buffer[0] == 'h' && buffer[1] == 'i');
	EX_STATUS(exfatVolume.Interface().Close(handle), ResultStatus::ok);
	EX_STATUS(exfatVolume.Unmount(), ResultStatus::ok);

	FatTest::Image fat = MakeFat();
	FatTest::Disk fatDisk(512, fat.Bytes());
	Mounted fatVolume;
	EX_STATUS(fatVolume.Mount(fatDisk), ResultStatus::ok);
	EX_TRUE(fatVolume.Interface().Type() == FileSystemType::fat12);
	EX_STATUS(fatVolume.Unmount(), ResultStatus::ok);
}


void TestVolumeRefusesAnUnknownVolume() {
	std::vector<uint8> blank(512 * 4096, 0);
	FatTest::Disk blankDisk(512, blank);
	Mounted volume;
	EX_STATUS(volume.Mount(blankDisk), ResultStatus::notRecognized);
	EX_TRUE(!volume.IsMounted());
}
}


int main() {
	TestProbeTellsTheTwoApart();
	TestVolumeMountsEachImage();
	TestVolumeRefusesAnUnknownVolume();

	if (failureCount != 0) {
		std::printf("exFAT volume tests failed: %d\n", failureCount);
		return 1;
	}

	std::printf("exFAT volume tests passed\n");
	return 0;
}
