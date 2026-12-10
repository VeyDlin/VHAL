#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Drivers/Memory/BlockDevice/PrefetchBlockDevice.h>
#include <Drivers/Memory/BlockDevice/RamBlockDevice.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <cstdio>
#include <memory>
#include <span>
#include <vector>


// Host tests of the read-ahead wrapper. The runner is a manual one: a started job stays pending until the test runs it, or until the
// wrapper calls Wait. The device is a RAM disk that records each call, with whether the call came from the job, and that counts the
// calls the device is entered while a job is outstanding but not running. A fault switch fails the next read calls.


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestPrefetchBlockDevice.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


void ExpectBytes(std::span<const uint8> actual, std::span<const uint8> expected, const char* expression, int line) {
	if (actual.size() != expected.size()) {
		failureCount++;
		std::fprintf(stderr, "TestPrefetchBlockDevice.cpp:%d: %s has %zu bytes, expected %zu\n", line, expression, actual.size(), expected.size());
		return;
	}

	for (std::size_t index = 0; index < actual.size(); index++) {
		if (actual[index] != expected[index]) {
			failureCount++;
			std::fprintf(stderr, "TestPrefetchBlockDevice.cpp:%d: %s differs at byte %zu\n", line, expression, index);
			return;
		}
	}
}


#define PREFETCH_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)
#define PREFETCH_BYTES(actual, expected) ExpectBytes(std::span<const uint8>(actual), std::span<const uint8>(expected), #actual, __LINE__)


constexpr uint32 blockSize = 512;
constexpr uint32 blockCount = 512;
constexpr uint32 windowBlocks = 128;
constexpr uint32 windowBytes = windowBlocks * blockSize;
constexpr uint32 minimumBlocks = 64;
constexpr std::size_t readBytes = static_cast<std::size_t>(minimumBlocks) * blockSize;


using Disk = RamBlockDevice<blockSize, blockCount>;


class ManualRunner;


// The RAM disk with the records. Each call is one entry; a read or write that the job makes has fromRunner set. The device is
// entered from the caller's thread while a job is outstanding and not running: that is counted in violations.
class RecordingDisk : public Disk {
public:
	struct Call {
		bool write = false;
		bool fromRunner = false;
		uint32 firstBlock = 0;
		uint32 blocks = 0;
	};


	std::vector<Call> calls;
	uint32 failReads = 0;
	uint32 violations = 0;
	const ManualRunner* runner = nullptr;


public:
	ResultStatus Read(uint32 firstBlock, std::span<uint8> data) override;
	ResultStatus Write(uint32 firstBlock, std::span<const uint8> data) override;


private:
	void Record(bool write, uint32 firstBlock, std::size_t bytes);
};


// Holds a started job until it is run. Start while a job is outstanding counts in startWhileOutstanding. The job is outstanding from
// its Start to the Wait that ends it; RunPending runs it at a moment of the test's choosing, and the job stays outstanding until Wait.
class ManualRunner {
public:
	uint32 starts = 0;
	uint32 startWhileOutstanding = 0;
	uint32 jobsRun = 0;


private:
	PrefetchJob job;
	bool pending = false;
	bool outstanding = false;
	bool running = false;


public:
	void Start(PrefetchJob next) {
		starts++;
		if (outstanding) {
			startWhileOutstanding++;
		}

		job = next;
		pending = true;
		outstanding = true;
	}


	void Wait() {
		if (!outstanding) {
			return;
		}

		RunPending();
		outstanding = false;
	}


	void RunPending() {
		if (!pending) {
			return;
		}

		pending = false;
		running = true;
		job.function(job.context);
		running = false;
		jobsRun++;
	}


	bool Outstanding() const {
		return outstanding;
	}


	bool Running() const {
		return running;
	}
};


ResultStatus RecordingDisk::Read(uint32 firstBlock, std::span<uint8> data) {
	Record(false, firstBlock, data.size());
	if (failReads > 0) {
		failReads--;
		return ResultStatus::readError;
	}

	return Disk::Read(firstBlock, data);
}


ResultStatus RecordingDisk::Write(uint32 firstBlock, std::span<const uint8> data) {
	Record(true, firstBlock, data.size());
	return Disk::Write(firstBlock, data);
}


void RecordingDisk::Record(bool write, uint32 firstBlock, std::size_t bytes) {
	Call call;
	call.write = write;
	call.fromRunner = runner != nullptr && runner->Running();
	call.firstBlock = firstBlock;
	call.blocks = static_cast<uint32>(bytes / blockSize);
	calls.push_back(call);

	if (runner != nullptr && runner->Outstanding() && !runner->Running()) {
		violations++;
	}
}


using Wrapper = PrefetchBlockDevice<windowBytes, ManualRunner>;


// A disk filled with a pattern that differs between blocks, a manual runner, and a wrapper over them. The wrapper is not initialised.
struct Fixture {
	RecordingDisk disk;
	ManualRunner runner;
	std::array<uint8, windowBytes> window{};
	Wrapper prefetch;


	Fixture() : prefetch(disk, runner, window, minimumBlocks) {
		disk.runner = &runner;
		std::span<uint8> storage = disk.Storage();
		for (std::size_t index = 0; index < storage.size(); index++) {
			storage[index] = static_cast<uint8>((index * 7U + index / blockSize) & 0xFFU);
		}
	}
};


std::unique_ptr<Fixture> MakeReadyFixture() {
	std::unique_ptr<Fixture> fixture = std::make_unique<Fixture>();
	PREFETCH_EQ(fixture->prefetch.Init(), ResultStatus::ok);
	return fixture;
}


uint32 CountCalls(const RecordingDisk& disk, bool write, bool fromRunner) {
	uint32 count = 0;
	for (const RecordingDisk::Call& call : disk.calls) {
		if (call.write == write && call.fromRunner == fromRunner) {
			count++;
		}
	}

	return count;
}


bool HasRunnerRead(const RecordingDisk& disk, uint32 firstBlock, uint32 blocks) {
	for (const RecordingDisk::Call& call : disk.calls) {
		if (!call.write && call.fromRunner && call.firstBlock == firstBlock && call.blocks == blocks) {
			return true;
		}
	}

	return false;
}


// The bytes of blocks from firstBlock on the disk, as a span of the RAM disk's storage.
std::span<const uint8> DiskBytes(Fixture& fixture, uint32 firstBlock, uint32 blocks) {
	return std::span<const uint8>(fixture.disk.Storage()).subspan(static_cast<std::size_t>(firstBlock) * blockSize, static_cast<std::size_t>(blocks) * blockSize);
}


void TestSequentialReadsServedFromPrefetch() {
	std::unique_ptr<Fixture> fixture = MakeReadyFixture();
	std::vector<uint8> data(readBytes);

	for (uint32 read = 0; read < 4; read++) {
		uint32 firstBlock = read * minimumBlocks;
		PREFETCH_EQ(fixture->prefetch.Read(firstBlock, data), ResultStatus::ok);
		PREFETCH_BYTES(data, DiskBytes(*fixture, firstBlock, minimumBlocks));

		// The job for the range after the one just read is started; the test runs it at a chosen moment on the third read.
		if (read == 2) {
			fixture->runner.RunPending();
		}
	}

	// The first range came from the caller's thread. Each later range was read by the job, once, and served from the window.
	PREFETCH_EQ(CountCalls(fixture->disk, false, false), 1);
	PREFETCH_EQ(CountCalls(fixture->disk, false, true), 3);
	PREFETCH_EQ(fixture->runner.starts, 4);
	PREFETCH_EQ(fixture->disk.violations, 0);
}


void TestSmallReadKeepsPrefetch() {
	std::unique_ptr<Fixture> fixture = MakeReadyFixture();
	std::vector<uint8> data(readBytes);
	std::vector<uint8> small(blockSize);

	PREFETCH_EQ(fixture->prefetch.Read(0, data), ResultStatus::ok);

	// A one-block read far from the window goes to the device and starts no prefetch. The window it had stays.
	PREFETCH_EQ(fixture->prefetch.Read(300, small), ResultStatus::ok);
	PREFETCH_BYTES(small, DiskBytes(*fixture, 300, 1));

	PREFETCH_EQ(fixture->prefetch.Read(minimumBlocks, data), ResultStatus::ok);
	PREFETCH_BYTES(data, DiskBytes(*fixture, minimumBlocks, minimumBlocks));

	PREFETCH_EQ(CountCalls(fixture->disk, false, false), 2);
	PREFETCH_EQ(CountCalls(fixture->disk, false, true), 1);
	PREFETCH_EQ(fixture->runner.starts, 2);
}


void TestWriteOverlapDropsWindow() {
	std::unique_ptr<Fixture> fixture = MakeReadyFixture();
	std::vector<uint8> data(readBytes);
	std::vector<uint8> changed(blockSize, 0x5AU);
	const uint32 changedBlock = 100;

	PREFETCH_EQ(fixture->prefetch.Read(0, data), ResultStatus::ok);

	// The write waits for the job, which reads the old bytes into the window. The write then overlaps that window, so the window is dropped.
	PREFETCH_EQ(fixture->prefetch.Write(changedBlock, changed), ResultStatus::ok);

	PREFETCH_EQ(fixture->prefetch.Read(minimumBlocks, data), ResultStatus::ok);
	PREFETCH_BYTES(data, DiskBytes(*fixture, minimumBlocks, minimumBlocks));

	// The read after the write goes to the device and sees the new bytes; the window is not served.
	PREFETCH_EQ(CountCalls(fixture->disk, false, false), 2);
	PREFETCH_EQ(CountCalls(fixture->disk, true, false), 1);
}


void TestWriteOutsideKeepsWindow() {
	std::unique_ptr<Fixture> fixture = MakeReadyFixture();
	std::vector<uint8> data(readBytes);
	std::vector<uint8> other(blockSize, 0x33U);

	PREFETCH_EQ(fixture->prefetch.Read(0, data), ResultStatus::ok);

	// Block 10 is outside the window of blocks 64 to 127, so the window stays and the next read is served from it.
	PREFETCH_EQ(fixture->prefetch.Write(10, other), ResultStatus::ok);

	PREFETCH_EQ(fixture->prefetch.Read(minimumBlocks, data), ResultStatus::ok);
	PREFETCH_BYTES(data, DiskBytes(*fixture, minimumBlocks, minimumBlocks));

	PREFETCH_EQ(CountCalls(fixture->disk, false, false), 1);
	PREFETCH_EQ(CountCalls(fixture->disk, false, true), 1);
	PREFETCH_EQ(CountCalls(fixture->disk, true, false), 1);
}


void TestFailedPrefetchNotServed() {
	std::unique_ptr<Fixture> fixture = MakeReadyFixture();
	std::vector<uint8> data(readBytes);

	// The job's read fails. The window is not served, and the read goes to the device, which succeeds this time.
	PREFETCH_EQ(fixture->prefetch.Read(0, data), ResultStatus::ok);
	fixture->disk.failReads = 1;
	PREFETCH_EQ(fixture->prefetch.Read(minimumBlocks, data), ResultStatus::ok);
	PREFETCH_BYTES(data, DiskBytes(*fixture, minimumBlocks, minimumBlocks));
	PREFETCH_EQ(CountCalls(fixture->disk, false, true), 1);
	PREFETCH_EQ(CountCalls(fixture->disk, false, false), 2);

	// The next range was read by a job that succeeded, so it is served.
	PREFETCH_EQ(fixture->prefetch.Read(2 * minimumBlocks, data), ResultStatus::ok);
	PREFETCH_BYTES(data, DiskBytes(*fixture, 2 * minimumBlocks, minimumBlocks));

	// The job's read and the device read both fail: the caller gets the device's status, and nothing is served.
	fixture->disk.failReads = 2;
	PREFETCH_EQ(fixture->prefetch.Read(3 * minimumBlocks, data), ResultStatus::readError);

	// With the faults cleared, the next read goes to the device and is correct.
	fixture->disk.failReads = 0;
	PREFETCH_EQ(fixture->prefetch.Read(3 * minimumBlocks, data), ResultStatus::ok);
	PREFETCH_BYTES(data, DiskBytes(*fixture, 3 * minimumBlocks, minimumBlocks));
}


void TestLastRangeClipped() {
	std::unique_ptr<Fixture> fixture = MakeReadyFixture();
	std::vector<uint8> long200(200 * static_cast<std::size_t>(blockSize));
	std::vector<uint8> windowRange(static_cast<std::size_t>(windowBlocks) * blockSize);
	std::vector<uint8> tail(56 * static_cast<std::size_t>(blockSize));

	// A read of 200 blocks starts the range after it, which the window clips to 128 blocks.
	PREFETCH_EQ(fixture->prefetch.Read(0, long200), ResultStatus::ok);
	PREFETCH_BYTES(long200, DiskBytes(*fixture, 0, 200));
	PREFETCH_EQ(fixture->prefetch.Read(200, windowRange), ResultStatus::ok);
	PREFETCH_BYTES(windowRange, DiskBytes(*fixture, 200, windowBlocks));
	PREFETCH_EQ(HasRunnerRead(fixture->disk, 200, windowBlocks), 1);

	// The read of blocks 328 to 455 starts the range after it, which is clipped to the device's end: 512 - 456 = 56 blocks, not the
	// window's 128.
	PREFETCH_EQ(fixture->prefetch.Read(328, windowRange), ResultStatus::ok);
	PREFETCH_BYTES(windowRange, DiskBytes(*fixture, 328, windowBlocks));
	PREFETCH_EQ(fixture->prefetch.Read(456, tail), ResultStatus::ok);
	PREFETCH_BYTES(tail, DiskBytes(*fixture, 456, 56));
	PREFETCH_EQ(HasRunnerRead(fixture->disk, 456, 56), 1);

	// The read that ends at the device's end starts no prefetch: three jobs in all, and none is outstanding.
	PREFETCH_EQ(fixture->runner.Outstanding(), 0);
	PREFETCH_EQ(fixture->runner.starts, 3);
}


void TestOutOfRangeAndBadSizes() {
	std::unique_ptr<Fixture> fixture = MakeReadyFixture();
	std::vector<uint8> partial(100);
	std::vector<uint8> three(3 * static_cast<std::size_t>(blockSize));
	std::vector<uint8> one(blockSize);

	// A size that is not a whole number of blocks, and ranges past the last block: the device returns its own codes.
	PREFETCH_EQ(fixture->prefetch.Read(0, partial), ResultStatus::invalidParameter);
	PREFETCH_EQ(fixture->prefetch.Read(blockCount - 1, three), ResultStatus::outOfRange);
	PREFETCH_EQ(fixture->prefetch.Write(blockCount - 1, three), ResultStatus::outOfRange);
	PREFETCH_EQ(fixture->prefetch.Read(blockCount, one), ResultStatus::outOfRange);
	PREFETCH_EQ(fixture->prefetch.Write(blockCount, one), ResultStatus::outOfRange);
	PREFETCH_EQ(fixture->runner.starts, 0);
}


void TestBeforeInitAndInitChecks() {
	std::unique_ptr<Fixture> fixture = std::make_unique<Fixture>();
	std::vector<uint8> data(blockSize);

	PREFETCH_EQ(fixture->prefetch.Read(0, data), ResultStatus::noInit);
	PREFETCH_EQ(fixture->prefetch.Write(0, data), ResultStatus::noInit);

	// A window that is not BufferBytes long, and a minimum of 0, are refused.
	std::array<uint8, windowBytes / 2> half{};
	Wrapper shortWindow(fixture->disk, fixture->runner, half, minimumBlocks);
	PREFETCH_EQ(shortWindow.Init(), ResultStatus::invalidParameter);

	Wrapper noMinimum(fixture->disk, fixture->runner, fixture->window, 0);
	PREFETCH_EQ(noMinimum.Init(), ResultStatus::invalidParameter);

	PREFETCH_EQ(fixture->prefetch.Init(), ResultStatus::ok);
	PREFETCH_EQ(fixture->prefetch.Read(0, data), ResultStatus::ok);
}


void TestInnerNotEnteredWhileJobPending() {
	std::unique_ptr<Fixture> fixture = MakeReadyFixture();
	std::vector<uint8> data(readBytes);
	std::vector<uint8> block(blockSize);

	// The check itself: a read of the device from the test while a job is pending is counted.
	PREFETCH_EQ(fixture->prefetch.Read(0, data), ResultStatus::ok);
	PREFETCH_EQ(fixture->disk.Read(400, block), ResultStatus::ok);
	PREFETCH_EQ(fixture->disk.violations, 1);
	fixture->runner.Wait();
	fixture->disk.violations = 0;

	// The wrapper's own sequence, with a write and a small read in between: no entry while a job is outstanding.
	for (uint32 read = 1; read < 4; read++) {
		PREFETCH_EQ(fixture->prefetch.Read(read * minimumBlocks, data), ResultStatus::ok);
	}

	PREFETCH_EQ(fixture->prefetch.Write(10, block), ResultStatus::ok);
	PREFETCH_EQ(fixture->prefetch.Read(400, block), ResultStatus::ok);
	PREFETCH_EQ(fixture->prefetch.Sync(), ResultStatus::ok);
	PREFETCH_EQ(fixture->disk.violations, 0);
	PREFETCH_EQ(fixture->runner.startWhileOutstanding, 0);
}


void TestIsPresentDropsWindow() {
	std::unique_ptr<Fixture> fixture = MakeReadyFixture();
	std::vector<uint8> data(readBytes);

	PREFETCH_EQ(fixture->prefetch.Read(0, data), ResultStatus::ok);

	// Sync waits for the job, so the window holds the range. The medium is then removed: IsPresent drops the window.
	PREFETCH_EQ(fixture->prefetch.Sync(), ResultStatus::ok);
	fixture->disk.SetPresent(false);
	PREFETCH_EQ(fixture->prefetch.IsPresent(), ResultStatus::notExist);
	fixture->disk.SetPresent(true);

	PREFETCH_EQ(fixture->prefetch.Read(minimumBlocks, data), ResultStatus::ok);
	PREFETCH_EQ(CountCalls(fixture->disk, false, false), 2);
}


} // namespace


int main() {
	TestSequentialReadsServedFromPrefetch();
	TestSmallReadKeepsPrefetch();
	TestWriteOverlapDropsWindow();
	TestWriteOutsideKeepsWindow();
	TestFailedPrefetchNotServed();
	TestLastRangeClipped();
	TestOutOfRangeAndBadSizes();
	TestBeforeInitAndInitChecks();
	TestInnerNotEnteredWhileJobPending();
	TestIsPresentDropsWindow();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestPrefetchBlockDevice: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestPrefetchBlockDevice: all checks passed\n");
	return 0;
}
