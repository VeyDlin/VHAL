# Prefetch Block Device

A read-ahead wrapper over any `IBlockDevice`. After a read of at least a minimum number of blocks, the wrapper asks a runner to read the next range of the same length into a window. The caller works on the data it has while the device reads the next range, and the following read is copied from the window. A card read that takes several milliseconds then overlaps the caller's work, such as the USB send of the previous data.

Header:

- `#include <Drivers/Memory/BlockDevice/PrefetchBlockDevice.h>`

## Using It

```cpp
#include <Drivers/Memory/BlockDevice/PrefetchBlockDevice.h>
#include <Drivers/Memory/BlockDevice/RamBlockDevice.h>
#include <array>

struct InlineRunner {
	void Start(PrefetchJob job) {
		job.function(job.context);
	}

	void Wait() {
	}
};

ResultStatus ReadAhead(IBlockDevice& card) {
	alignas(64) static std::array<uint8, 65536> window{};
	static InlineRunner runner;
	PrefetchBlockDevice<65536, InlineRunner> prefetch(card, runner, window, 64);
	ResultStatus status = prefetch.Init();
	if (status != ResultStatus::ok) {
		return status;
	}

	std::array<uint8, 32768> data{};
	return prefetch.Read(0, data);
}
```

`InlineRunner` runs the job at once, which is correct and useful in a test. A real runner starts the job on a thread and returns, so the card read runs while the caller works.

## Window

The window is a span of exactly `BufferBytes` bytes that the caller gives to the constructor. The caller places it, for example as a static array with `alignas(64)`, so a DMA device gets a cache-line aligned buffer. The wrapper does not own the window, so the window must outlive the wrapper.

`Init()` checks the window: it must be `BufferBytes` long, `BufferBytes` must be a whole number of blocks, and the minimum must be at least 1. It returns `invalidParameter` otherwise. Until a successful `Init()`, `Read` and `Write` return `noInit`.

The prefetch length is the length of the read just served, clipped to the window and to the end of the device.

## Runner

The runner is a template argument with two functions:

| Function | Description |
|----------|-------------|
| `void Start(PrefetchJob job)` | Begins the job on the runner's thread and returns at once. The job is `function(context)`, called once |
| `void Wait()` | Blocks until the started job has returned. Returns at once when no job is outstanding |

The wrapper calls `Start` at most once between two `Wait` calls. A runner allocates nothing.

The runner is a parameter so the wrapper's logic runs on a host, where a test runner runs the job at a chosen moment, and so the thread belongs to the RTOS that the application uses.

## Methods

| Method | Returns | Description |
|--------|---------|-------------|
| `Init()` | `ResultStatus` | Checks the window and reads the block size |
| `GetBlockSize()` | `uint32` | The device's block size. Forwarded without a wait |
| `GetBlockCount()` | `uint32` | The device's block count. Forwarded without a wait |
| `Read(firstBlock, data)` | `ResultStatus` | Serves the range from the window when the window holds it, otherwise reads the device |
| `Write(firstBlock, data)` | `ResultStatus` | Writes the device and drops the window when the write overlaps it |
| `Sync()` | `ResultStatus` | Waits for the job, then the device's `Sync()` |
| `IsReadOnly()` | `ResultStatus` | Waits for the job, then the device's `IsReadOnly()` |
| `IsPresent()` | `ResultStatus` | Waits for the job, then the device's `IsPresent()`. A medium that is gone drops the window |

Rules:

- A read is served from the window only when the window holds the whole range and its job read it without an error. Otherwise the read goes to the device, and the device's status is returned.
- A read below the minimum number of blocks starts no prefetch and keeps a finished one, so a file system's table read between two data reads keeps the data prefetch.
- A range the device refuses (not a whole number of blocks, or past its end) is forwarded, so the device returns its own status.
- The caller's thread waits for an outstanding job before it enters the device. The device is never called from two threads at once, and the caller never reads a window the job is filling.
- `GetBlockSize()` and `GetBlockCount()` are not I/O, and `IBlockDevice` allows them from any context. They are forwarded without a wait.
- The destructor waits for an outstanding job, so the job never writes to a window that is gone.

## Writes

A write waits for the job and then goes to the device. It drops the window when its blocks overlap the blocks the window holds, and it also drops the window when the write fails, because the device may have written some of its blocks. A write that does not overlap the window keeps it.

## Tests

The host tests are in `Common/Drivers/Memory/BlockDevice/.test/TestPrefetchBlockDevice.cpp`, run by `./test.cmd BlockDevice`. They use a manual runner that keeps the started job pending until the test runs it or the wrapper waits, and a RAM disk that records each call with whether the job made it. The tests check the window hits, the bytes against the disk, the small read that keeps the window, the writes that drop it, the failed job, the clipped last range, the range errors, and that the device is never entered while a job is outstanding.
