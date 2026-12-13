#pragma once
#include <BenchProtocol.h>
#include <Drivers/Memory/Nor/SpiNor.h>
#include <array>
#include <cstddef>
#include <span>


namespace DemoUsbBench {
	// The FillFlash job and the flash reads of the flash source. The job erases the flash from address 0 with 64 KB block erases, then programs
	// the bench pattern a page at a time, so the stored bytes equal the RAM pattern from its first byte. StartFill() runs in the request
	// handler and only records the job; Step() runs in the main loop, one erase or one page per call, so the USB keeps going between steps.
	// The reads of the flash source also run in the main loop (ReadBytes()). The fill and a flash read never run at the same time: the
	// source is refused while a fill runs, and a fill is refused while the source is Flash (see BenchFunction).
	class BenchFlash {
	private:
		// The erase unit of FillFlash: the 64 KB block erase (command D8h) covers this many bytes.
		static constexpr uint32 eraseBlockBytes = 65536U;
		// The program unit: one page program (command 02h) takes this many bytes.
		static constexpr uint32 pageBytes = 256U;
		// The bound of each wait for the flash to end an erase or a program. Above the part's maxima (2000 ms for the 64 KB block).
		static constexpr uint32 readyTimeoutMs = 3000U;
		// Megabytes in the progress lines: decimal, as the Mbit/s lines are.
		static constexpr uint64 megabyteBytes = 1000000ULL;


		SpiNor<Address3>& chip;
		// The job's state and progress. The request handler reads them and StartFill() writes them, under a critical section. filledBytes is
		// one 32-bit store, so Step() sets it without one.
		BenchProtocol::FlashState state = BenchProtocol::FlashState::Idle;
		uint32 fillLength = 0;
		uint32 filledBytes = 0;
		uint32 elapsedMs = 0;
		uint64 startMs = 0;
		// The main loop's own position in the job. StartFill() resets them only when no job runs.
		uint32 eraseBlockCount = 0;
		uint32 nextEraseBlock = 0;
		uint32 nextProgramAddress = 0;
		bool announced = false;
		BenchProtocol::PatternGenerator generator;
		std::array<uint8, pageBytes> page{};


	public:
		explicit BenchFlash(SpiNor<Address3>& flashChip);


		// Starts the job for blocks FlashBlockBytes units. Returns invalidParameter for a count outside 1 to FlashMaximumBlocks, and busy while
		// a job runs. The job itself runs in Step(). Callable from the request handler.
		ResultStatus StartFill(uint32 blocks);


		// The state, the filled length and the elapsed time of the job (the running time while it is Busy).
		void GetStatus(BenchProtocol::FlashStatus& status) const;


		bool IsDone() const;


		uint32 GetFilledBytes() const;


		// Runs one step of the job: one erase or one page. Returns false when no job runs. Main loop only.
		bool Step();


		// Reads the length bytes at address of the chip. Main loop only: it blocks until the read ends.
		ResultStatus ReadBytes(uint32 address, std::span<uint8> data);


	private:
		void Fail(ResultStatus status, const char* phase, uint32 address);


		void Finish();


		uint32 ElapsedNow() const;
	};
}
