#pragma once
#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Utilities/Buffer/CopyBytes.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <cstddef>
#include <span>


// A unit of work for a runner: the runner calls function(context) once, on its own thread. The job holds no allocation, so a runner
// keeps it by value.
struct PrefetchJob {
	void (*function)(void* context) = nullptr;
	void* context = nullptr;
};


// A read-ahead wrapper of a block device. After a read of at least the minimum number of blocks, it asks the runner to read the next
// range of the same length into its window. The caller works on the data it has, and the next read of that range is copied from the
// window, so the device's read time and the caller's work overlap. A card read of 64 KB takes several milliseconds while the USB send
// of the previous 64 KB takes as long; the window lets both run at once.
//
// Window: the caller gives the window as a span of exactly BufferBytes bytes. The caller places it, for example as a static array with
// alignas(64), so that a DMA device gets an aligned buffer. The wrapper does not own the window, so it must outlive the wrapper. Init
// returns invalidParameter when the span is not BufferBytes long, when BufferBytes is not a whole number of blocks, or when the
// minimum is 0.
//
// Runner: a type with two functions.
//   void Start(PrefetchJob job): begins the job on the runner's thread and returns at once.
//   void Wait(): blocks until the started job, if any, has returned. Wait with no job outstanding returns at once.
// The wrapper calls Start at most once between two Waits, and it calls Wait before it uses the device, the window or its own state. A
// runner allocates nothing. The runner is a parameter, not a fixed thread, for two reasons: the wrapper's logic runs on a host, where a
// test runner runs the job when the test chooses, and the thread belongs to the RTOS that the application uses.
//
// Ordering: the caller's thread waits for an outstanding job before it enters the device, so the device is never called from two
// threads at once, and the caller never reads a window that the job is still filling. Geometry (GetBlockSize and GetBlockCount) is not
// I/O and IBlockDevice allows it from any context, so it goes to the device without a wait.
//
// Writes: a write waits, goes to the device, and then drops the window when its blocks overlap the blocks the window holds. A write
// that does not overlap keeps the window. A write that fails also drops it, because the device may have written some of its blocks.
// Sync and IsReadOnly wait and forward. IsPresent waits, and it drops the window when the medium is gone, because the next medium may
// hold other blocks.
//
// Errors: a range the device refuses (misaligned, or past its end) is forwarded, so the device returns its own code. A window that
// was read with an error is not served, and the read goes to the device, which returns its own status. Before a successful Init, Read
// and Write return noInit.
//
//   alignas(64) static std::array<uint8, 65536> window;
//   PrefetchBlockDevice<65536, Runner> prefetch(card, runner, window, 64);
//   if (prefetch.Init() == ResultStatus::ok) {
//       prefetch.Read(first, data);
//   }
template<uint32 BufferBytes, typename Runner>
class PrefetchBlockDevice : public IBlockDevice {
	static_assert(BufferBytes > 0, "the window holds at least one byte");

private:
	IBlockDevice& device;
	Runner& runner;
	std::span<uint8> window;
	uint32 minimumPrefetchBlocks = 0;
	uint32 blockSize = 0;
	bool initialized = false;
	bool jobOutstanding = false;
	bool windowValid = false;
	uint32 windowFirstBlock = 0;
	uint32 windowBlockCount = 0;
	ResultStatus windowStatus = ResultStatus::ok;


public:
	PrefetchBlockDevice(
		IBlockDevice& innerDevice,
		Runner& prefetchRunner,
		std::span<uint8> prefetchWindow,
		uint32 minimumBlocks)
		: device(innerDevice), runner(prefetchRunner), window(prefetchWindow), minimumPrefetchBlocks(minimumBlocks)
	{
	}


	// The job must not outlive the window, so the destructor waits for it.
	~PrefetchBlockDevice() {
		WaitForJob();
	}


	// Checks the window and reads the block size. Waits for an outstanding job first and drops the window. Returns invalidParameter
	// when a check fails, and then the wrapper is not initialised.
	ResultStatus Init() {
		WaitForJob();
		initialized = false;
		windowValid = false;

		uint32 size = device.GetBlockSize();
		if (size == 0 || BufferBytes % size != 0 || window.size() != BufferBytes || minimumPrefetchBlocks == 0) {
			return ResultStatus::invalidParameter;
		}

		blockSize = size;
		initialized = true;
		return ResultStatus::ok;
	}


	// Not I/O, so it is forwarded without a wait: the device's block size is constant, and IBlockDevice allows it from any context.
	uint32 GetBlockSize() const override {
		return device.GetBlockSize();
	}


	uint32 GetBlockCount() const override {
		return device.GetBlockCount();
	}


	ResultStatus Read(uint32 firstBlock, std::span<uint8> data) override {
		if (!initialized) {
			return ResultStatus::noInit;
		}

		WaitForJob();

		if (IBlockDevice::CheckRange(blockSize, device.GetBlockCount(), firstBlock, data.size()) != ResultStatus::ok) {
			return device.Read(firstBlock, data);
		}

		uint32 blocks = static_cast<uint32>(data.size() / blockSize);
		bool served = windowValid && firstBlock >= windowFirstBlock && firstBlock + blocks <= windowFirstBlock + windowBlockCount;
		if (served) {
			std::size_t offset = static_cast<std::size_t>(firstBlock - windowFirstBlock) * blockSize;
			CopyBytes(data.data(), window.data() + offset, data.size());
		} else {
			ResultStatus status = device.Read(firstBlock, data);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		// A small read starts no prefetch and leaves a finished one in place, so a FAT sector read between two data reads keeps the data
		// prefetch.
		if (blocks >= minimumPrefetchBlocks) {
			StartPrefetch(firstBlock + blocks, blocks);
		}

		return ResultStatus::ok;
	}


	ResultStatus Write(uint32 firstBlock, std::span<const uint8> data) override {
		if (!initialized) {
			return ResultStatus::noInit;
		}

		WaitForJob();

		uint32 blockCount = device.GetBlockCount();
		if (IBlockDevice::CheckRange(blockSize, blockCount, firstBlock, data.size()) != ResultStatus::ok) {
			return device.Write(firstBlock, data);
		}

		ResultStatus status = device.Write(firstBlock, data);

		uint32 blocks = static_cast<uint32>(data.size() / blockSize);
		bool overlaps = firstBlock < windowFirstBlock + windowBlockCount && windowFirstBlock < firstBlock + blocks;
		if (overlaps) {
			windowValid = false;
		}

		return status;
	}


	ResultStatus Sync() override {
		WaitForJob();
		return device.Sync();
	}


	ResultStatus IsReadOnly() override {
		WaitForJob();
		return device.IsReadOnly();
	}


	ResultStatus IsPresent() override {
		WaitForJob();

		ResultStatus status = device.IsPresent();
		if (status != ResultStatus::ok) {
			windowValid = false;
		}

		return status;
	}


private:
	// Waits for the outstanding job, if any, and keeps the window only when the job read it without an error.
	void WaitForJob() {
		if (!jobOutstanding) {
			return;
		}

		runner.Wait();
		jobOutstanding = false;
		windowValid = windowStatus == ResultStatus::ok;
	}


	// Asks the runner to read the range that starts at nextBlock. The length is the length of the read just served, clipped to the
	// window and to the end of the device. Nothing starts past the end.
	void StartPrefetch(uint32 nextBlock, uint32 readBlocks) {
		uint32 blockCount = device.GetBlockCount();
		if (nextBlock >= blockCount) {
			return;
		}

		uint32 windowBlocks = BufferBytes / blockSize;
		windowFirstBlock = nextBlock;
		windowBlockCount = std::min(readBlocks, std::min(windowBlocks, blockCount - nextBlock));
		windowValid = false;
		jobOutstanding = true;
		runner.Start(PrefetchJob{ &RunPrefetchJob, this });
	}


	// The job, on the runner's thread: reads the window's range from the device into the window.
	static void RunPrefetchJob(void* context) {
		PrefetchBlockDevice* self = static_cast<PrefetchBlockDevice*>(context);
		std::size_t bytes = static_cast<std::size_t>(self->windowBlockCount) * self->blockSize;
		self->windowStatus = self->device.Read(self->windowFirstBlock, self->window.first(bytes));
	}
};
