#include <Stm32F4FlashSim.h>
#include <VHAL.h>
#include <Adapter/Port/STM32/F4/FLASHAdapterF4.h>
#include <cstdint>
#include <cstdio>


// Register-level cases of the F4 FLASH adapter on the model of Stm32F4FlashSim.h: the F411 sector map (RM0383 section 3.3, Table 4),
// the program parallelism of each supply range (RM0383 section 3.5.2, Table 6), the erase maxima per PSIZE (DS10314 Table 45), and the
// refusals without a supply or on a locked part. The unit-by-unit write runs on the part only: the port's region is 32 bits wide, and
// a host buffer can sit above that, so the board check covers the write.


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestFlashAdapterF4.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


#define F4_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)


constexpr uint32_t Kb = 1024;
constexpr uint32_t IdleStart = 0x20000000UL;
constexpr uint32_t IdleEnd = 0x20000000UL + 1024;


// Resets the model to an unlocked, idle part.
void ResetModel() {
	FakeFlashRegisters = FLASH_TypeDef{};
}


// Gives the port its supply. The region is not used by these cases, so it is a range the erase does not touch.
void Bind(FLASHAdapterF4& adapter, uint32_t supplyMv) {
	FLASHAdapterF4::Parameters parameters;
	parameters.startAddress = IdleStart;
	parameters.endAddress = IdleEnd;
	parameters.supplyMv = supplyMv;
	adapter.SetParameters(parameters);
}


// The sector map of the F411: start and size of every sector, and an address in each.
void TestSectorMap() {
	const uint32_t starts[8] = { 0x08000000UL, 0x08004000UL, 0x08008000UL, 0x0800C000UL, 0x08010000UL, 0x08020000UL, 0x08040000UL,
		0x08060000UL };
	const uint32_t sizes[8] = { 16 * Kb, 16 * Kb, 16 * Kb, 16 * Kb, 64 * Kb, 128 * Kb, 128 * Kb, 128 * Kb };

	ResetModel();
	FLASHAdapterF4 adapter;
	for (uint32_t sector = 0; sector < 8; sector++) {
		F4_EQ(adapter.GetSectorStart(sector), starts[sector]);
		F4_EQ(adapter.GetSectorSize(sector), sizes[sector]);
		F4_EQ(adapter.GetSectorNumber(starts[sector]), sector);
		F4_EQ(adapter.GetSectorNumber(starts[sector] + sizes[sector] / 2), sector);
		F4_EQ(adapter.GetSectorNumber(starts[sector] + sizes[sector] - 1), sector);
	}

	F4_EQ(adapter.GetSectorNumber(0x08000000UL - 1), FLASHAdapterF4::NoSector);
	F4_EQ(adapter.GetSectorNumber(0x08080000UL), FLASHAdapterF4::NoSector);
	F4_EQ(adapter.GetSectorStart(8), 0);
	F4_EQ(adapter.GetSectorSize(8), 0);
}


// Each supply range, at its edges, gives the PSIZE, the unit, and the row of the erase table (RM0383 Table 6).
void TestSupplyRanges() {
	struct Range {
		uint32_t mv;
		uint32_t psize;
		uint32_t unit;
		uint32_t row;
	};

	const Range inside[] = {
		{ 3600, 0x200UL, 4, 2 },
		{ 2700, 0x200UL, 4, 2 },
		{ 2699, 0x100UL, 2, 1 },
		{ 2100, 0x100UL, 2, 1 },
		{ 2099, 0x000UL, 1, 0 },
		{ 1700, 0x000UL, 1, 0 },
	};

	for (const Range& range : inside) {
		uint32_t psize = 0;
		uint32_t unit = 0;
		uint32_t row = 0;
		F4_EQ(FLASHAdapterF4::ParallelismForSupply(range.mv, psize, unit, row), true);
		F4_EQ(psize, range.psize);
		F4_EQ(unit, range.unit);
		F4_EQ(row, range.row);
	}

	const uint32_t outside[] = { 0, 1699, 3601, 5000 };
	for (uint32_t mv : outside) {
		uint32_t psize = 0;
		uint32_t unit = 0;
		uint32_t row = 0;
		F4_EQ(FLASHAdapterF4::ParallelismForSupply(mv, psize, unit, row), false);
	}
}


// The port takes the range through SetParameters, and every erase after it uses that PSIZE and the bound of that PSIZE.
void TestParallelismThroughParameters() {
	const uint32_t supply[3] = { 1800, 2300, 3300 };
	const uint32_t psizeOfRange[3] = { 0x000UL, 0x100UL, 0x200UL };
	const uint32_t unit[3] = { 1, 2, 4 };
	const uint32_t bound16[3] = { 2400, 600, 500 };
	const uint32_t bound64[3] = { 4000, 1400, 1100 };
	const uint32_t bound128[3] = { 16000, 2600, 2000 };

	for (uint32_t i = 0; i < 3; i++) {
		ResetModel();
		FLASHAdapterF4 adapter;
		Bind(adapter, supply[i]);
		F4_EQ(adapter.GetProgramUnitBytes(), unit[i]);
		F4_EQ(adapter.GetEraseTimeoutMs(0), bound16[i]);
		F4_EQ(adapter.GetEraseTimeoutMs(4), bound64[i]);
		F4_EQ(adapter.GetEraseTimeoutMs(5), bound128[i]);

		F4_EQ(adapter.StartSectorErase(5), ResultStatus::ok);
		F4_EQ(FakeFlashRegisters.CR & FLASH_CR_PSIZE, psizeOfRange[i]);
		F4_EQ((FakeFlashRegisters.CR & FLASH_CR_SNB_Msk) >> FLASH_CR_SNB_Pos, 5);
		F4_EQ((FakeFlashRegisters.CR & FLASH_CR_STRT) != 0, 1);
		F4_EQ(adapter.WaitOperation(bound128[i]), ResultStatus::ok);
		F4_EQ((FakeFlashRegisters.CR & FLASH_CR_SER) != 0, 0);
	}
}


// A supply that is missing or outside the table refuses the parameters, and the port keeps what it had.
void TestMissingOrOutOfRangeSupplyRefused() {
	ResetModel();
	FLASHAdapterF4 adapter;
	F4_EQ(adapter.GetProgramUnitBytes(), 0);
	F4_EQ(adapter.GetEraseTimeoutMs(0), 0);
	F4_EQ(adapter.StartSectorErase(0), ResultStatus::invalidParameter);
	F4_EQ(FakeFlashRegisters.CR & FLASH_CR_SER, 0);

	FLASHAdapterF4::Parameters none;
	none.startAddress = IdleStart;
	none.endAddress = IdleEnd;
	F4_EQ(adapter.SetParameters(none), ResultStatus::invalidParameter);
	F4_EQ(adapter.GetProgramUnitBytes(), 0);

	Bind(adapter, 3300);
	F4_EQ(adapter.GetProgramUnitBytes(), 4);

	FLASHAdapterF4::Parameters low = none;
	low.supplyMv = 1600;
	F4_EQ(adapter.SetParameters(low), ResultStatus::invalidParameter);
	F4_EQ(adapter.GetProgramUnitBytes(), 4);
	F4_EQ(adapter.GetEraseTimeoutMs(5), 2000);
}


// A locked part refuses the erase start, and an erase with no parallelism given is refused before it reaches the flash.
void TestLockedPartRefusesErase() {
	ResetModel();
	FLASHAdapterF4 adapter;
	Bind(adapter, 3300);
	FakeFlashRegisters.CR = FLASH_CR_LOCK;
	F4_EQ(adapter.StartSectorErase(0), ResultStatus::error);
	F4_EQ(FakeFlashRegisters.CR & FLASH_CR_SER, 0);
}


// The end of the code: an image that ends at or below a sector start is below it, and one that reaches into it is not.
void TestEndsBelowSector() {
	ResetModel();
	FLASHAdapterF4 adapter;
	F4_EQ(adapter.EndsBelowSector(0x08020000UL, 5), true);
	F4_EQ(adapter.EndsBelowSector(0x08010000UL, 5), true);
	F4_EQ(adapter.EndsBelowSector(0x08020001UL, 5), false);
	F4_EQ(adapter.EndsBelowSector(0x08030000UL, 5), false);
	F4_EQ(adapter.EndsBelowSector(0x08000000UL, 8), false);
}


// A halfword write needs a unit of 2 bytes or more: at x8 (1700 to 2099 mV) it is refused before the flash is touched. At x16 and at
// x32 the unit check passes, and the write goes on to the region check; an address outside the region is refused there (error), which
// touches nothing.
void TestHalfWordWriteFollowsUnit() {
	ResetModel();
	FLASHAdapterF4 adapter;
	Bind(adapter, 1800);
	F4_EQ(adapter.Write(reinterpret_cast<uint16_t*>(0x20000100UL), 0x1234), ResultStatus::invalidParameter);
	F4_EQ(FakeFlashRegisters.CR & FLASH_CR_PG, 0);

	ResetModel();
	FLASHAdapterF4 x16;
	Bind(x16, 2300);
	F4_EQ(x16.Write(reinterpret_cast<uint16_t*>(0x30000000UL), 0x1234), ResultStatus::error);

	ResetModel();
	FLASHAdapterF4 x32;
	Bind(x32, 3300);
	F4_EQ(x32.Write(reinterpret_cast<uint16_t*>(0x30000000UL), 0x1234), ResultStatus::error);
}


// A busy part does not hang the caller: each wait gives up after its datasheet bound and returns timeout. One of each kind: the halfword
// program (ProgramTimeoutMs), the mass erase (the bound of its PSIZE), and the option-byte programming (the largest bound, see the adapter).
void TestBusyPartTimesOut() {
	ResetModel();
	FLASHAdapterF4 program;
	Bind(program, 3300);
	FakeFlashRegisters.SR.value = FLASH_SR_BSY;
	F4_EQ(program.Write(reinterpret_cast<uint16_t*>(0x20000100UL), 0x1234), ResultStatus::timeout);
	F4_EQ(FakeFlashRegisters.CR & FLASH_CR_PG, 0);

	ResetModel();
	FLASHAdapterF4 erase;
	Bind(erase, 3300);
	FakeFlashRegisters.SR.value = FLASH_SR_BSY;
	F4_EQ(erase.MassErase(), ResultStatus::timeout);

	ResetModel();
	FLASHAdapterF4 options;
	Bind(options, 3300);
	FakeFlashRegisters.SR.value = FLASH_SR_BSY;
	F4_EQ(options.WriteOptionBytes(0), ResultStatus::timeout);
}


} // namespace


int main() {
	TestSectorMap();
	TestSupplyRanges();
	TestParallelismThroughParameters();
	TestMissingOrOutOfRangeSupplyRefused();
	TestLockedPartRefusesErase();
	TestEndsBelowSector();
	TestHalfWordWriteFollowsUnit();
	TestBusyPartTimesOut();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestFlashAdapterF4: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestFlashAdapterF4: all checks passed\n");
	return 0;
}
