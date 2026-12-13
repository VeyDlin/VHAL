#include <DemoUsbBench/Flash/BenchFlash.h>
#include <System/System.h>


namespace DemoUsbBench {


BenchFlash::BenchFlash(SpiNor<Address3>& flashChip) : chip(flashChip) {
}


ResultStatus BenchFlash::StartFill(uint32 blocks) {
	if (blocks == 0 || blocks > BenchProtocol::FlashMaximumBlocks) {
		return ResultStatus::invalidParameter;
	}

	System::CriticalSection(true);
	if (state == BenchProtocol::FlashState::Busy) {
		System::CriticalSection(false);
		return ResultStatus::busy;
	}

	fillLength = blocks * BenchProtocol::FlashBlockBytes;
	eraseBlockCount = (fillLength + eraseBlockBytes - 1U) / eraseBlockBytes;
	nextEraseBlock = 0;
	nextProgramAddress = 0;
	generator.Reset();
	announced = false;
	filledBytes = 0;
	elapsedMs = 0;
	startMs = System::GetMs();
	state = BenchProtocol::FlashState::Busy;
	System::CriticalSection(false);
	return ResultStatus::ok;
}


void BenchFlash::GetStatus(BenchProtocol::FlashStatus& status) const {
	System::CriticalSection(true);
	status.state = static_cast<uint32>(state);
	status.filledBytes = filledBytes;
	if (state == BenchProtocol::FlashState::Busy) {
		status.elapsedMs = ElapsedNow();
	} else {
		status.elapsedMs = elapsedMs;
	}

	System::CriticalSection(false);
}


bool BenchFlash::IsDone() const {
	return state == BenchProtocol::FlashState::Done;
}


uint32 BenchFlash::GetFilledBytes() const {
	return filledBytes;
}


bool BenchFlash::Step() {
	if (state != BenchProtocol::FlashState::Busy) {
		return false;
	}

	if (!announced) {
		announced = true;
		System::console << "fill started: " << (fillLength / megabyteBytes) << " MB from address 0" << Console::endl;
	}

	if (nextEraseBlock < eraseBlockCount) {
		uint32 address = nextEraseBlock * eraseBlockBytes;
		ResultStatus status = chip.EraseBlock64(RawFlashAddress{ address, 0 });
		if (status == ResultStatus::ok) {
			status = chip.WaitReady(readyTimeoutMs);
		}

		if (status != ResultStatus::ok) {
			Fail(status, "erase 64 KB at", address);
			return true;
		}

		nextEraseBlock++;
		return true;
	}

	if (nextProgramAddress < fillLength) {
		uint32 address = nextProgramAddress;
		generator.Fill(std::span<uint8>(page));
		ResultStatus status = chip.Program(RawFlashAddress{ address, 0 }, std::span<const uint8>(page));
		if (status == ResultStatus::ok) {
			status = chip.WaitReady(readyTimeoutMs);
		}

		if (status != ResultStatus::ok) {
			Fail(status, "program page at", address);
			return true;
		}

		nextProgramAddress += pageBytes;
		filledBytes = nextProgramAddress;
		if (static_cast<uint64>(address) / megabyteBytes != static_cast<uint64>(nextProgramAddress) / megabyteBytes) {
			uint64 bytesDone = nextProgramAddress;
			uint64 milliseconds = ElapsedNow();
			System::console << "fill " << (bytesDone / megabyteBytes) << " MB done in " << milliseconds << " ms" << Console::endl;
		}

		return true;
	}

	Finish();
	return true;
}


ResultStatus BenchFlash::ReadBytes(uint32 address, std::span<uint8> data) {
	return chip.Read(RawFlashAddress{ address, 0 }, data);
}


// Ends the job with an error. The progress is kept: filledBytes is the length programmed before the failing step.
void BenchFlash::Fail(ResultStatus status, const char* phase, uint32 address) {
	System::CriticalSection(true);
	elapsedMs = ElapsedNow();
	state = BenchProtocol::FlashState::Failed;
	System::CriticalSection(false);

	System::console << "fill failed: " << phase << " " << address << " status " << static_cast<uint32>(status)
		<< " after " << (filledBytes / megabyteBytes) << " MB in " << elapsedMs << " ms" << Console::endl;
}


// Ends the job well. The rate is bytes times 8 over the time, in Mbit/s with two decimals: the bits are in units of 10^6 bits.
void BenchFlash::Finish() {
	System::CriticalSection(true);
	elapsedMs = ElapsedNow();
	filledBytes = fillLength;
	state = BenchProtocol::FlashState::Done;
	System::CriticalSection(false);

	uint64 milliseconds = elapsedMs;
	if (milliseconds == 0) {
		milliseconds = 1;
	}

	// hundredths of Mbit/s: bits * 100 / (ms * 1000)
	uint64 hundredths = static_cast<uint64>(fillLength) * 8ULL * 100ULL / (milliseconds * 1000ULL);
	System::console << "fill done: " << (fillLength / megabyteBytes) << " MB in " << elapsedMs << " ms at " << (hundredths / 100ULL) << ".";
	if (hundredths % 100ULL < 10ULL) {
		System::console << "0";
	}

	System::console << (hundredths % 100ULL) << " Mbit/s" << Console::endl;
}


uint32 BenchFlash::ElapsedNow() const {
	return static_cast<uint32>(System::GetMs() - startMs);
}


}
