#include <DemoNor/DemoNor.h>
#include <Bsp.h>
#include <Drivers/Bus/FlashBus/SpiFlashBus.h>
#include <Drivers/Memory/Nor/IC/W25Q128JV.h>
#include <Drivers/Memory/Nor/SpiNor.h>
#include <Drivers/Memory/Nor/SpiNorSfdp.h>
#include <Protocols/Rtt/RttChannel.h>
#include <array>
#include <span>


namespace DemoNor {
namespace {


// The console: RTT channel 0, 1 KB up and 64 bytes down. System::console writes to it through the handler set in Run.
RttChannel<1024, 64> rtt;

// The flash layout. The test erases and programs only the top 64 KB, 0xFF0000 to 0xFFFFFF.
constexpr uint32 topBlockAddress = 0xFF0000U;
constexpr uint32 topBlockBytes = 0x10000U;
constexpr uint32 sectorAddress = 0xFFF000U;
constexpr uint32 sectorBytes = 0x1000U;
constexpr uint32 pageBytes = 0x100U;
constexpr uint32 readAddress = 0x000000U;
constexpr uint32 readTotalBytes = 0x100000U;
constexpr uint32 chunkBytes = 0x1000U;

// The SPI clock of the flash: 8 MHz, the fastest the wiring of the demo is set up for. The ready timeout bounds each wait for a program or
// an erase, above the part's maxima (400 ms for the sector erase, 2000 ms for the 64 KB block).
constexpr uint32 flashMaxHz = 8000000U;
constexpr uint32 readyTimeoutMs = 3000U;

// The bytes of the JEDEC ID and of the unique ID.
constexpr std::size_t jedecIdBytes = 3;
constexpr std::size_t uniqueIdBytes = 8;

// The dummy clocks of the unique ID command, in clocks (a multiple of eight).
constexpr uint8 uniqueIdDummyClocks = 32;

// The RAM the test uses: one chunk for reads and the counter pattern of one sector.
std::array<uint8, chunkBytes> chunk{};
std::array<uint8, sectorBytes> pattern{};

SpiFlashBus<SpiAdapterNRF52> bus(Bsp::flashSpi);

// The flash is the datasheet entry. SFDP (step 2) only reports the part's own table; it never changes this entry.
SpiNor<Address3> flash(bus, SpiNor<Address3>::Config{ .busyTimeoutMs = 0, .chipIndex = 0, .part = &SpiNorIC::W25Q128JV });


// The console of System, which the handler routes to rtt.
Console& Out() {
	return System::console;
}


void PrintHex(uint32 value) {
	Out() << "0x" << Print::Format::Hex << value << Print::Format::Dec;
}


// One 64-bit value as a single hex number with all sixteen digits, high word first.
void PrintHex64(uint32 high, uint32 low) {
	const char digits[] = "0123456789ABCDEF";
	char text[17]{};
	for (uint32 index = 0; index < 8; index++) {
		text[index] = digits[(high >> (28 - 4 * index)) & 0xFU];
		text[8 + index] = digits[(low >> (28 - 4 * index)) & 0xFU];
	}

	Out() << "0x" << static_cast<const char*>(text);
}


void PrintStatus(ResultStatus status) {
	Out() << "status " << static_cast<uint32>(status);
}


// The time of a step, from the core cycle counter (64 MHz). A step is shorter than the wrap of the 32-bit counter, about 67 s.
uint32 Mark() {
	return System::GetCoreTick();
}


void PrintTime(uint32 start) {
	uint32 cycles = System::GetCoreTick() - start;
	uint64 microseconds = static_cast<uint64>(cycles) * 1000000ULL / System::GetCoreClock();
	Out() << microseconds << " us";
}


// The rate of bytes moved since start, in Mbit/s with two decimals: bits times the clock over the cycles, divided by 10^6.
void PrintRate(uint64 bytes, uint32 start) {
	uint32 cycles = System::GetCoreTick() - start;
	if (cycles == 0) {
		cycles = 1;
	}

	uint64 bitsPerSecond = bytes * 8ULL * System::GetCoreClock() / cycles;
	uint64 hundredths = bitsPerSecond / 10000ULL;
	Out() << hundredths / 100 << ".";
	if (hundredths % 100 < 10) {
		Out() << "0";
	}

	Out() << hundredths % 100 << " Mbit/s";
}


// True when the bytes at address lie inside the top 64 KB, the only region the test may erase or program.
bool IsTopBlock(uint32 address, uint32 bytes) {
	return address >= topBlockAddress && bytes <= topBlockBytes && address - topBlockAddress <= topBlockBytes - bytes;
}


// The byte the counter pattern holds at index: the low eight bits of the index.
uint8 PatternByte(uint32 index) {
	return static_cast<uint8>(index);
}


FlashTransaction Command(uint8 opcode) {
	FlashTransaction transaction;
	transaction.opcode = opcode;
	return transaction;
}


void PrintDevice() {
	System::DeviceId deviceId = System::GetDeviceId();

	Out() << "FICR part ";
	PrintHex(NRF_FICR->INFO.PART);
	Out() << " variant ";
	PrintHex(NRF_FICR->INFO.VARIANT);
	Out() << " device id ";
	PrintHex64(deviceId.words[1], deviceId.words[0]);
	Out() << Console::endl;
}


// Reads the JEDEC ID (9Fh) and prints it. The expected answer is EF 40 18, or EF 70 18 for the other ordering option.
ResultStatus ReadJedecId() {
	std::array<uint8, jedecIdBytes> id{};
	ResultStatus status = bus.Read(Command(0x9F), std::span<uint8>(id));

	Out() << "1 JEDEC ID ";
	PrintHex(id[0]);
	Out() << " ";
	PrintHex(id[1]);
	Out() << " ";
	PrintHex(id[2]);
	Out() << " ";
	PrintStatus(status);
	Out() << Console::endl;
	return status;
}


// Reads the part's own SFDP table (5Ah) and prints the geometry it reports. A failure is printed and the run goes on with the datasheet
// entry, which the flash already uses.
ResultStatus ParseSfdp() {
	SpiNorChip discovered{};
	ResultStatus status = SpiNorSfdp::Discover(bus, 0, discovered);

	Out() << "2 SFDP ";
	PrintStatus(status);
	if (status == ResultStatus::ok) {
		Out() << " capacity " << discovered.capacity << " page " << discovered.pageBytes << " sector " << discovered.sectorBytes;
	} else {
		Out() << " (continuing with the datasheet entry)";
	}

	Out() << Console::endl;
	return status;
}


// Reads the unique ID (4Bh, with four dummy bytes) and the status registers 1 and 2 (05h and 35h). Each read is printed, and a failed
// read does not stop the others.
ResultStatus ReadIdentityAndStatus() {
	ResultStatus result = ResultStatus::ok;

	FlashTransaction uniqueIdCommand = Command(0x4B);
	uniqueIdCommand.dummyCycles = uniqueIdDummyClocks;
	std::array<uint8, uniqueIdBytes> uniqueId{};
	ResultStatus status = bus.Read(uniqueIdCommand, std::span<uint8>(uniqueId));
	if (status != ResultStatus::ok) {
		result = status;
	}

	Out() << "3 unique ID ";
	for (uint8 value : uniqueId) {
		PrintHex(value);
		Out() << " ";
	}

	PrintStatus(status);
	Out() << Console::endl;

	std::array<uint8, 1> status1{};
	status = bus.Read(Command(0x05), std::span<uint8>(status1));
	if (status != ResultStatus::ok) {
		result = status;
	}

	Out() << "3 status 1 ";
	PrintHex(status1[0]);
	Out() << " ";
	PrintStatus(status);
	Out() << Console::endl;

	std::array<uint8, 1> status2{};
	status = bus.Read(Command(0x35), std::span<uint8>(status2));
	if (status != ResultStatus::ok) {
		result = status;
	}

	Out() << "3 status 2 ";
	PrintHex(status2[0]);
	Out() << " ";
	PrintStatus(status);
	Out() << Console::endl;
	return result;
}


// Reads bytes at address into chunk-sized pieces and counts the bytes that are not 0xFF.
ResultStatus CountNotBlank(uint32 address, uint32 bytes, uint32& notBlank) {
	notBlank = 0;
	for (uint32 offset = 0; offset < bytes; offset += chunkBytes) {
		ResultStatus status = flash.Read(RawFlashAddress{ address + offset, 0 }, std::span<uint8>(chunk));
		if (status != ResultStatus::ok) {
			return status;
		}

		for (uint8 value : chunk) {
			if (value != 0xFF) {
				notBlank++;
			}
		}
	}

	return ResultStatus::ok;
}


// Erases the 4 KB sector, checks that it reads back as all 0xFF, programs the counter pattern page by page, and reads it back to compare.
// A failed erase or a sector that is not blank ends this step before any program. The steps after it still run.
ResultStatus EraseSectorProgramAndVerify() {
	uint32 start = Mark();
	ResultStatus status = flash.Erase(RawFlashAddress{ sectorAddress, 0 });
	if (status == ResultStatus::ok) {
		status = flash.WaitReady(readyTimeoutMs);
	}

	Out() << "4 erase 4 KB at ";
	PrintHex(sectorAddress);
	Out() << " ";
	PrintStatus(status);
	Out() << " in ";
	PrintTime(start);
	Out() << Console::endl;
	if (status != ResultStatus::ok) {
		Out() << "4 no program after a failed erase" << Console::endl;
		return status;
	}

	uint32 notBlank = 0;
	status = CountNotBlank(sectorAddress, sectorBytes, notBlank);
	Out() << "5 blank read back: " << notBlank << " bytes not 0xFF ";
	PrintStatus(status);
	Out() << Console::endl;
	if (status != ResultStatus::ok || notBlank != 0) {
		Out() << "5 no program into a sector that is not blank" << Console::endl;
		return ResultStatus::error;
	}

	for (uint32 index = 0; index < sectorBytes; index++) {
		pattern[index] = PatternByte(index);
	}

	start = Mark();
	for (uint32 page = 0; page < sectorBytes / pageBytes; page++) {
		const uint32 offset = page * pageBytes;
		status = flash.Program(RawFlashAddress{ sectorAddress + offset, 0 },
			std::span<const uint8>(pattern.data() + offset, pageBytes));
		if (status != ResultStatus::ok) {
			break;
		}
	}
	if (status == ResultStatus::ok) {
		status = flash.WaitReady(readyTimeoutMs);
	}

	Out() << "6 program 4 KB as a counter, page by page ";
	PrintStatus(status);
	Out() << " in ";
	PrintTime(start);
	Out() << Console::endl;
	if (status != ResultStatus::ok) {
		return status;
	}

	uint32 mismatches = 0;
	for (uint32 offset = 0; offset < sectorBytes; offset += chunkBytes) {
		status = flash.Read(RawFlashAddress{ sectorAddress + offset, 0 }, std::span<uint8>(chunk));
		if (status != ResultStatus::ok) {
			break;
		}

		for (uint32 index = 0; index < chunkBytes; index++) {
			if (chunk[index] != pattern[offset + index]) {
				mismatches++;
			}
		}
	}

	Out() << "6 read back and compare: " << mismatches << " mismatched bytes ";
	PrintStatus(status);
	Out() << Console::endl;
	if (status != ResultStatus::ok) {
		return status;
	}

	return mismatches == 0 ? ResultStatus::ok : ResultStatus::error;
}


// Erases the 64 KB block at the top of the flash and checks that it reads back as all 0xFF.
ResultStatus EraseBlockAndCheckBlank() {
	uint32 start = Mark();
	ResultStatus status = flash.EraseBlock64(RawFlashAddress{ topBlockAddress, 0 });
	if (status == ResultStatus::ok) {
		status = flash.WaitReady(readyTimeoutMs);
	}

	Out() << "7 erase 64 KB at ";
	PrintHex(topBlockAddress);
	Out() << " ";
	PrintStatus(status);
	Out() << " in ";
	PrintTime(start);
	Out() << Console::endl;
	if (status != ResultStatus::ok) {
		return status;
	}

	uint32 notBlank = 0;
	status = CountNotBlank(topBlockAddress, topBlockBytes, notBlank);
	Out() << "7 blank check: " << notBlank << " bytes not 0xFF ";
	PrintStatus(status);
	Out() << Console::endl;
	if (status != ResultStatus::ok) {
		return status;
	}

	return notBlank == 0 ? ResultStatus::ok : ResultStatus::error;
}


// Reads 1 MB from address 0 in chunks and prints the time and the rate.
ResultStatus ReadOneMegabyte() {
	uint32 start = Mark();
	ResultStatus status = ResultStatus::ok;
	for (uint32 offset = 0; offset < readTotalBytes; offset += chunkBytes) {
		status = flash.Read(RawFlashAddress{ readAddress + offset, 0 }, std::span<uint8>(chunk));
		if (status != ResultStatus::ok) {
			break;
		}
	}

	Out() << "8 read 1 MB from 0x0 ";
	PrintStatus(status);
	Out() << " in ";
	PrintTime(start);
	Out() << " at ";
	PrintRate(readTotalBytes, start);
	Out() << Console::endl;
	return status;
}


// The whole test, in the order of the brief. Every step prints its result and the run goes on to the next step, even after a failure.
// The only skip is the program after a failed erase, which is inside step 4.
void RunFlashTest() {
	SpiAdapterNRF52::Parameters parameters;
	parameters.maxSpeedHz = flashMaxHz;
	parameters.chipSelectPin = &Bsp::flashChipSelect;

	Result<uint32> set = Bsp::flashSpi.SetParameters(parameters);
	if (!set.IsOk()) {
		Out() << "spi setup failed, no step can run" << Console::endl;
		return;
	}

	Out() << "spi clock " << set.Value() << " Hz" << Console::endl;

	ReadJedecId();

	ResultStatus status = flash.Init();
	Out() << "init ";
	PrintStatus(status);
	Out() << Console::endl;

	ParseSfdp();
	ReadIdentityAndStatus();

	if (!IsTopBlock(sectorAddress, sectorBytes)) {
		Out() << "4 sector outside the top 64 KB, not erased" << Console::endl;
	} else {
		EraseSectorProgramAndVerify();
	}

	if (!IsTopBlock(topBlockAddress, topBlockBytes)) {
		Out() << "7 block outside the top 64 KB, not erased" << Console::endl;
	} else {
		EraseBlockAndCheckBlank();
	}

	ReadOneMegabyte();
}


}


void Run() {
	rtt.Start();
	System::SetWriteHandler([](const char* text, size_t length) {
		rtt.Write(text, length);
	});
	System::SetReadHandler([]() -> int {
		return rtt.Read();
	});

	Out() << "nRF52840 NOR test" << Console::endl;
	PrintDevice();
	RunFlashTest();
	Out() << "done" << Console::endl;
}


}
