#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Utilities/FileSystem/Contract/FileSystemTypes.h>
#include <Utilities/FileSystem/Contract/IFileSystem.h>
#include <Utilities/FileSystem/Contract/Volume.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstdio>
#include <span>
#include <string_view>


// Host tests of the file system contract: the mode and handle types, the Volume over a compile-time module list, and the
// selection of the first module that recognizes the volume. The modules are fakes; the FAT module has its own tests.


namespace {


int failureCount = 0;


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestContract.cpp:%d: %s is %llu, expected %llu\n", line, expression, actual, expected);
	}
}


void ExpectStatus(ResultStatus actual, ResultStatus expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestContract.cpp:%d: %s is %u, expected %u\n", line, expression, static_cast<unsigned>(actual), static_cast<unsigned>(expected));
	}
}


void ExpectType(FileSystemType actual, FileSystemType expected, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestContract.cpp:%d: the type is %u, expected %u\n", line, static_cast<unsigned>(actual), static_cast<unsigned>(expected));
	}
}


#define CT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)
#define CT_STATUS(actual, expected) ExpectStatus(actual, expected, #actual, __LINE__)
#define CT_TYPE(actual, expected) ExpectType(actual, expected, __LINE__)


// A medium that does nothing: the fake modules ignore it.
class NullDisk : public IBlockDevice {
public:
	uint32 GetBlockSize() const override {
		return 512;
	}


	uint32 GetBlockCount() const override {
		return 1;
	}


	ResultStatus Read(uint32 firstBlock, std::span<uint8> data) override {
		(void)firstBlock;
		(void)data;
		return ResultStatus::notExist;
	}


	ResultStatus Write(uint32 firstBlock, std::span<const uint8> data) override {
		(void)firstBlock;
		(void)data;
		return ResultStatus::notExist;
	}


	ResultStatus Sync() override {
		return ResultStatus::ok;
	}


	ResultStatus IsReadOnly() override {
		return ResultStatus::ok;
	}


	ResultStatus IsPresent() override {
		return ResultStatus::ok;
	}
};


// A module of the contract test: it recognizes the volume or does not, and stubs every other call.
template<FileSystemType TypeValue, bool RecognizeValue>
class FakeFileSystem : public IFileSystem {
public:
	ResultStatus Mount(IBlockDevice& volume, MountOptions options) override {
		(void)volume;
		(void)options;
		return RecognizeValue ? ResultStatus::ok : ResultStatus::notRecognized;
	}


	ResultStatus Unmount() override {
		return ResultStatus::ok;
	}


	FileSystemType Type() const override {
		return TypeValue;
	}


	ResultStatus Open(std::string_view path, OpenMode mode, FileHandle& handle) override {
		(void)path;
		(void)mode;
		(void)handle;
		return ResultStatus::notSupported;
	}


	ResultStatus Read(FileHandle handle, std::span<uint8> data, std::size_t& bytesRead) override {
		(void)handle;
		(void)data;
		bytesRead = 0;
		return ResultStatus::notSupported;
	}


	ResultStatus Write(FileHandle handle, std::span<const uint8> data, std::size_t& bytesWritten) override {
		(void)handle;
		(void)data;
		bytesWritten = 0;
		return ResultStatus::notSupported;
	}


	ResultStatus Seek(FileHandle handle, int64 offset, SeekOrigin origin, uint64& position) override {
		(void)handle;
		(void)offset;
		(void)origin;
		position = 0;
		return ResultStatus::notSupported;
	}


	ResultStatus Close(FileHandle handle) override {
		(void)handle;
		return ResultStatus::notSupported;
	}


	ResultStatus Sync(FileHandle handle) override {
		(void)handle;
		return ResultStatus::notSupported;
	}


	ResultStatus Stat(std::string_view path, FileStat& stat) override {
		(void)path;
		(void)stat;
		return ResultStatus::notSupported;
	}


	ResultStatus OpenDirectory(std::string_view path, DirectoryHandle& handle) override {
		(void)path;
		(void)handle;
		return ResultStatus::notSupported;
	}


	ResultStatus ReadDirectory(DirectoryHandle handle, DirectoryEntry& entry, std::span<char> name) override {
		(void)handle;
		(void)entry;
		(void)name;
		return ResultStatus::notSupported;
	}


	ResultStatus CloseDirectory(DirectoryHandle handle) override {
		(void)handle;
		return ResultStatus::notSupported;
	}


	ResultStatus Rename(std::string_view from, std::string_view to) override {
		(void)from;
		(void)to;
		return ResultStatus::notSupported;
	}


	ResultStatus Remove(std::string_view path) override {
		(void)path;
		return ResultStatus::notSupported;
	}


	ResultStatus MakeDirectory(std::string_view path) override {
		(void)path;
		return ResultStatus::notSupported;
	}


	ResultStatus RemoveDirectory(std::string_view path) override {
		(void)path;
		return ResultStatus::notSupported;
	}
};


using FakeFat = FakeFileSystem<FileSystemType::fat12, true>;
using FakeOther = FakeFileSystem<FileSystemType::fat16, true>;
using FakeNone = FakeFileSystem<FileSystemType::fat32, false>;


class LargeFake : public FakeFat {
public:
	std::array<uint8, 64> state{};
};


class SmallFake : public FakeFat {
};


// The variant holds the largest module, so the Volume is at least that large.
static_assert(sizeof(Volume<SmallFake, LargeFake>) >= sizeof(LargeFake), "the Volume is at least its largest module");


void TestOpenModeFlags() {
	OpenMode mode = OpenMode::read | OpenMode::write;
	CT_EQ(HasMode(mode, OpenMode::read), 1);
	CT_EQ(HasMode(mode, OpenMode::write), 1);
	CT_EQ(HasMode(mode, OpenMode::create), 0);
	CT_EQ(HasMode(OpenMode::write | OpenMode::append, OpenMode::append), 1);
}


void TestHandleDefaults() {
	FileHandle file;
	DirectoryHandle directory;
	CT_EQ(file.index, InvalidHandleIndex);
	CT_EQ(directory.index, InvalidHandleIndex);
	CT_EQ(file.generation, 0);
	CT_EQ(directory.generation, 0);
}


void TestVolumeTakesTheFirstModuleThatRecognizes() {
	NullDisk disk;
	Volume<FakeFat, FakeOther> volume;
	MountOptions options;

	CT_STATUS(volume.Mount(disk, options), ResultStatus::ok);
	CT_TYPE(volume.Interface().Type(), FileSystemType::fat12);
	CT_EQ(volume.IsMounted(), 1);
}


void TestVolumeSkipsAModuleThatDoesNotRecognize() {
	NullDisk disk;
	Volume<FakeNone, FakeOther> volume;

	CT_STATUS(volume.Mount(disk), ResultStatus::ok);
	CT_TYPE(volume.Interface().Type(), FileSystemType::fat16);
}


void TestVolumeReportsNoModule() {
	NullDisk disk;
	Volume<FakeNone> volume;

	CT_STATUS(volume.Mount(disk), ResultStatus::notRecognized);
	CT_EQ(volume.IsMounted(), 0);
}


void TestVolumeRefusesASecondMount() {
	NullDisk disk;
	Volume<FakeFat> volume;

	CT_STATUS(volume.Mount(disk), ResultStatus::ok);
	CT_STATUS(volume.Mount(disk), ResultStatus::deviceOrResourceBusy);
	CT_STATUS(volume.Unmount(), ResultStatus::ok);
	CT_STATUS(volume.Unmount(), ResultStatus::noInit);
}


void TestStatAndEntryDefaults() {
	FileStat stat;
	DirectoryEntry entry;
	CT_EQ(stat.isDirectory, 0);
	CT_EQ(stat.size, 0);
	CT_EQ(stat.hasModifiedTime, 0);
	CT_EQ(entry.nameLength, 0);
	CT_EQ(entry.nameTruncated, 0);
}
}


int main() {
	TestOpenModeFlags();
	TestHandleDefaults();
	TestVolumeTakesTheFirstModuleThatRecognizes();
	TestVolumeSkipsAModuleThatDoesNotRecognize();
	TestVolumeReportsNoModule();
	TestVolumeRefusesASecondMount();
	TestStatAndEntryDefaults();

	if (failureCount != 0) {
		std::fprintf(stderr, "%d contract test(s) failed\n", failureCount);
		return 1;
	}

	std::printf("contract tests passed\n");
	return 0;
}
