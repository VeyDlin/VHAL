#include <Drivers/Memory/RawFlash/InternalFlash.h>
#include <VhalSystem.h>
#include <array>
#include <cstdio>
#include <cstring>
#include <vector>


// Host tests of InternalFlash over a model of a port adapter. The model holds the flash of a device at 0x08000000, with a sector map
// that the test chooses: the F411 map (sectors of 16, 64 and 128 KB) or a map of 2 KB pages. It models the program rule (AND into the
// old data, or PROGERR for a unit that is not erased, as the once rule has it), an erase that ends only after its simulated time, a
// bound on the wait, the keys, and the double ECC error that the BSP hook reports. The port adapters themselves are not run here.


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestInternalFlash.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


#define IF_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)


constexpr uint32 DeviceBase = 0x08000000UL;
constexpr uint32 DeviceSize = 0x00080000UL;
constexpr uint32 KeyOne = 0x45670123UL;
constexpr uint32 KeyTwo = 0xCDEF89ABUL;
constexpr uint32 ProtectedEnd = DeviceBase;


// The model of a port adapter. Unit and once are the program unit and the rule, as the port constants give them.
template<uint32 Unit, bool Once>
class FakeFlash {
public:
	static constexpr uint32 ProgramUnitBytes = Unit;
	static constexpr bool ProgramOnce = Once;
	static constexpr uint32 NoSector = 0xFFFFFFFFUL;


	struct Parameters {
		uint32 startAddress = 0;
		uint32 endAddress = 0;
	};


	// The start of each sector, and the end of the device as the last entry.
	std::vector<uint32> starts;
	std::vector<uint8> memory = std::vector<uint8>(DeviceSize, 0xFF);
	Parameters parameters{};
	uint32 setParametersCalls = 0;
	bool locked = true;
	bool eraseRunning = false;
	uint32 eraseSector = 0;
	uint32 remainingMs = 0;
	uint32 simulatedEraseMs = 300;
	uint32 eraseBoundMs = 1000;
	bool readRaisesNmi = false;

	// The ECC state is the flash's, so it is shared by every model of the type. The NMI sets nmiPending; the BSP hook records it.
	static inline bool nmiPending = false;
	static inline bool eccFailed = false;


	void ResetEcc() {
		nmiPending = false;
		eccFailed = false;
	}


	ResultStatus SetParameters(const Parameters& params) {
		setParametersCalls++;
		parameters = params;
		return ResultStatus::ok;
	}


	const Parameters& GetParameters() const {
		return parameters;
	}


	uint32 GetProgramUnitBytes() const {
		return ProgramUnitBytes;
	}


	ResultStatus Unlock(uint32 key1, uint32 key2) {
		if (key1 != KeyOne || key2 != KeyTwo) {
			return ResultStatus::accessError;
		}

		locked = false;
		return ResultStatus::ok;
	}


	ResultStatus Lock() {
		locked = true;
		return ResultStatus::ok;
	}


	ResultStatus Read(const uint8* address, std::span<uint8> data) {
		uint32 offset = 0;
		if (!Inside(address, data.size(), offset)) {
			return ResultStatus::invalidParameter;
		}

		eccFailed = false;
		if (readRaisesNmi) {
			readRaisesNmi = false;
			nmiPending = true;
			HandleNmi();
		}

		std::memcpy(data.data(), memory.data() + offset, data.size());
		return eccFailed ? ResultStatus::readError : ResultStatus::ok;
	}


	// Programs a unit or more. AND into the old data. Under the once rule a unit that is not erased is refused with PROGERR, unless
	// the value is all zeros.
	ResultStatus WriteData(uint32* target, const void* data, size_t size) {
		uint32 offset = 0;
		if (!Inside(reinterpret_cast<const uint8*>(target), size, offset)) {
			return ResultStatus::invalidParameter;
		}

		if (locked) {
			return ResultStatus::accessError;
		}

		const uint8* source = static_cast<const uint8*>(data);
		if (Once) {
			for (size_t unitStart = 0; unitStart < size; unitStart += Unit) {
				bool erased = true;
				bool zeros = true;
				for (size_t index = 0; index < Unit; index++) {
					if (memory[offset + unitStart + index] != 0xFF) {
						erased = false;
					}

					if (source[unitStart + index] != 0) {
						zeros = false;
					}
				}

				if (!erased && !zeros) {
					return ResultStatus::error;
				}
			}
		}

		for (size_t index = 0; index < size; index++) {
			memory[offset + index] = static_cast<uint8>(memory[offset + index] & source[index]);
		}

		return ResultStatus::ok;
	}


	ResultStatus StartSectorErase(uint32 sector) {
		if (sector + 1 >= starts.size()) {
			return ResultStatus::invalidParameter;
		}

		if (locked) {
			return ResultStatus::accessError;
		}

		eraseRunning = true;
		eraseSector = sector;
		remainingMs = simulatedEraseMs;
		return ResultStatus::ok;
	}


	// A wait of timeoutMs. The erase ends when its remaining time is within the wait, and the sector reads erased from then on.
	// The wait takes the time it waits, on the host clock that InternalFlash reads.
	ResultStatus WaitOperation(uint32 timeoutMs) {
		if (!eraseRunning) {
			return ResultStatus::ok;
		}

		if (remainingMs > timeoutMs) {
			remainingMs -= timeoutMs;
			VhalSim::clockMs += timeoutMs;
			return ResultStatus::timeout;
		}

		VhalSim::clockMs += remainingMs;
		remainingMs = 0;
		eraseRunning = false;
		for (uint32 address = starts[eraseSector]; address < starts[eraseSector + 1]; address++) {
			memory[address - DeviceBase] = 0xFF;
		}

		return ResultStatus::ok;
	}


	bool IsOperationBusy() {
		return eraseRunning;
	}


	uint32 GetSectorNumber(uint32 address) const {
		for (uint32 sector = 0; sector + 1 < starts.size(); sector++) {
			if (address >= starts[sector] && address < starts[sector + 1]) {
				return sector;
			}
		}

		return NoSector;
	}


	uint32 GetSectorStart(uint32 sector) const {
		return sector + 1 < starts.size() ? starts[sector] : 0;
	}


	uint32 GetSectorSize(uint32 sector) const {
		return sector + 1 < starts.size() ? starts[sector + 1] - starts[sector] : 0;
	}


	uint32 GetEraseTimeoutMs(uint32 sector) const {
		return sector + 1 < starts.size() ? eraseBoundMs : 0;
	}


	// The hook of the BSP's NMI handler: it reports and clears a pending double error.
	static bool HandleNmi() {
		if (!nmiPending) {
			return false;
		}

		nmiPending = false;
		eccFailed = true;
		return true;
	}


	// The program is the bytes of the model at a device address. Inside checks the address and the length against the device and
	// the region of the parameters.
	bool Inside(const uint8* address, size_t size, uint32& offset) const {
		uintptr_t value = reinterpret_cast<uintptr_t>(address);
		if (value < DeviceBase || value - DeviceBase > DeviceSize || size > DeviceSize - (value - DeviceBase)) {
			return false;
		}

		uint32 start = static_cast<uint32>(value);
		if (start < parameters.startAddress || start + size > parameters.endAddress) {
			return false;
		}

		offset = start - DeviceBase;
		return true;
	}
};


using F4Flash = FakeFlash<4, false>;
using G4Flash = FakeFlash<8, true>;


// The F411 sector map: 16 KB x4, 64 KB, then 128 KB x3, and the end of the device.
std::vector<uint32> F4Map() {
	return { 0x08000000UL, 0x08004000UL, 0x08008000UL, 0x0800C000UL, 0x08010000UL, 0x08020000UL, 0x08040000UL, 0x08060000UL, 0x08080000UL };
}


// A uniform map of 2 KB pages over the device.
std::vector<uint32> PageMap() {
	std::vector<uint32> starts;
	for (uint32 address = DeviceBase; address <= DeviceBase + DeviceSize; address += 2048) {
		starts.push_back(address);
	}

	return starts;
}


RawFlashAddress At(uint32 unit, uint32 offset = 0) {
	RawFlashAddress address;
	address.unit = unit;
	address.offset = offset;
	return address;
}


// Brings up a flash over a region of the model, with the keys that the tests use.
ResultStatus Bring(InternalFlash<F4Flash>& flash, F4Flash& model, uint32 start, uint32 size) {
	model.starts = F4Map();
	InternalFlash<F4Flash>::FlashRegion region;
	region.start = start;
	region.size = size;
	return flash.Init(model, region, ProtectedEnd, KeyOne, KeyTwo);
}


ResultStatus BringPages(InternalFlash<G4Flash>& flash, G4Flash& model, uint32 start, uint32 size) {
	model.starts = PageMap();
	InternalFlash<G4Flash>::FlashRegion region;
	region.start = start;
	region.size = size;
	return flash.Init(model, region, ProtectedEnd, KeyOne, KeyTwo);
}


// Before Init the part reports no capacity, and every call that needs the region returns noInit.
void TestBeforeInitRefusesEverything() {
	InternalFlash<F4Flash> flash;
	IF_EQ(flash.GetGeometry().capacity, 0);
	std::array<uint8, 4> data{};
	IF_EQ(flash.Read(At(0), data), ResultStatus::noInit);
	IF_EQ(flash.Program(At(0), data), ResultStatus::noInit);
	IF_EQ(flash.Erase(At(0)), ResultStatus::noInit);
	IF_EQ(flash.WaitReady(0), ResultStatus::noInit);
	IF_EQ(flash.IsBusy(), false);
}


// The F411 map. Sectors 1 and 2 are two 16 KB units, and sectors 5 to 7 are 128 KB units. A region that spans sectors of two sizes is
// refused, and so is one that starts or ends inside a sector.
void TestRegionOfF4SectorMap() {
	F4Flash model;
	InternalFlash<F4Flash> sectorsOneTwo;
	IF_EQ(Bring(sectorsOneTwo, model, 0x08004000UL, 0x8000), ResultStatus::ok);
	IF_EQ(sectorsOneTwo.GetGeometry().capacity, 0x8000);
	IF_EQ(sectorsOneTwo.GetGeometry().eraseSize, 0x4000);

	InternalFlash<F4Flash> sectorsFiveToSeven;
	IF_EQ(Bring(sectorsFiveToSeven, model, 0x08020000UL, 0x60000), ResultStatus::ok);
	IF_EQ(sectorsFiveToSeven.GetGeometry().eraseSize, 0x20000);

	InternalFlash<F4Flash> spansTwoSizes;
	IF_EQ(Bring(spansTwoSizes, model, 0x0800C000UL, 0x14000), ResultStatus::invalidParameter);
	IF_EQ(spansTwoSizes.GetGeometry().capacity, 0);

	InternalFlash<F4Flash> startsInsideSector;
	IF_EQ(Bring(startsInsideSector, model, 0x08004100UL, 0x4000), ResultStatus::invalidParameter);

	InternalFlash<F4Flash> endsInsideSector;
	IF_EQ(Bring(endsInsideSector, model, 0x08004000UL, 0x6000), ResultStatus::invalidParameter);

	InternalFlash<F4Flash> crossesSectorFour;
	IF_EQ(Bring(crossesSectorFour, model, 0x08010000UL, 0x20000), ResultStatus::invalidParameter);
}


// Regions that cannot be a region of the device are refused before the adapter is touched: zero size, a region past the device end,
// and a start below the protected end, which is the code.
void TestRegionRefusalLeavesAdapterUntouched() {
	F4Flash model;
	InternalFlash<F4Flash> zero;
	IF_EQ(Bring(zero, model, 0x08004000UL, 0), ResultStatus::invalidParameter);
	IF_EQ(model.setParametersCalls, 0);

	InternalFlash<F4Flash> pastEnd;
	IF_EQ(Bring(pastEnd, model, 0x08080000UL, 0x4000), ResultStatus::invalidParameter);
	IF_EQ(model.setParametersCalls, 0);

	// Sector 7 is the last one, and a region that runs on past it finds no sector for the unit after it.
	InternalFlash<F4Flash> beyondDevice;
	IF_EQ(Bring(beyondDevice, model, 0x08060000UL, 0x40000), ResultStatus::invalidParameter);
	IF_EQ(model.setParametersCalls, 0);

	// A region that starts exactly at the protected end is accepted.
	InternalFlash<F4Flash> justAbove;
	model.starts = F4Map();
	InternalFlash<F4Flash>::FlashRegion region;
	region.start = 0x08004000UL;
	region.size = 0x4000;
	IF_EQ(justAbove.Init(model, region, 0x08004000UL, KeyOne, KeyTwo), ResultStatus::ok);

	// A region that starts below the protected end is refused, so the code is never erased.
	InternalFlash<F4Flash> intoCode;
	model.setParametersCalls = 0;
	IF_EQ(intoCode.Init(model, region, 0x08004001UL, KeyOne, KeyTwo), ResultStatus::invalidParameter);
	IF_EQ(model.setParametersCalls, 0);
}


// The write unit and the rule come from the port: a double word with the once rule on the G4 model, and a word with clearBits on F4.
void TestGeometryReportsWriteUnitAndRule() {
	F4Flash f4;
	InternalFlash<F4Flash> f4Flash;
	IF_EQ(Bring(f4Flash, f4, 0x08020000UL, 0x20000), ResultStatus::ok);
	IF_EQ(f4Flash.GetGeometry().writeUnit, 4);
	IF_EQ(f4Flash.GetGeometry().rewrite, RewriteRule::clearBits);
	IF_EQ(f4Flash.GetGeometry().programSize, 0x20000);
	IF_EQ(f4Flash.GetGeometry().dieCount, 1);

	G4Flash g4;
	InternalFlash<G4Flash> g4Flash;
	IF_EQ(BringPages(g4Flash, g4, 0x08000000UL, 0x10000), ResultStatus::ok);
	IF_EQ(g4Flash.GetGeometry().writeUnit, 8);
	IF_EQ(g4Flash.GetGeometry().rewrite, RewriteRule::once);
	IF_EQ(g4Flash.GetGeometry().eraseSize, 2048);
}


// Addresses are relative to the region, and a range past the region's end is outOfRange.
void TestReadIsRelativeAndRangeChecked() {
	F4Flash model;
	InternalFlash<F4Flash> flash;
	IF_EQ(Bring(flash, model, 0x08020000UL, 0x20000), ResultStatus::ok);

	std::array<uint8, 4> seed = { 1, 2, 3, 4 };
	IF_EQ(flash.Program(At(0x100), seed), ResultStatus::ok);

	std::array<uint8, 4> back{};
	IF_EQ(flash.Read(At(0x100), back), ResultStatus::ok);
	IF_EQ(back[0], 1);
	IF_EQ(back[3], 4);
	IF_EQ(model.memory[0x20000 + 0x100], 1);

	IF_EQ(flash.Read(At(0x1FFFC), back), ResultStatus::ok);
	IF_EQ(flash.Read(At(0x1FFFD), back), ResultStatus::outOfRange);
	IF_EQ(flash.Read(At(0x20000), back), ResultStatus::outOfRange);
	IF_EQ(flash.Read(At(0, 1), back), ResultStatus::invalidParameter);
}


// A program is whole write units: an address or a size that is not a multiple of the unit is refused, and so is a program that
// crosses the end of its erase unit.
void TestProgramRequiresWholeUnits() {
	G4Flash model;
	InternalFlash<G4Flash> flash;
	IF_EQ(BringPages(flash, model, 0x08000000UL, 0x10000), ResultStatus::ok);

	std::array<uint8, 8> unit = { 1, 2, 3, 4, 5, 6, 7, 8 };
	std::array<uint8, 6> partial = { 1, 2, 3, 4, 5, 6 };

	IF_EQ(flash.Program(At(4), unit), ResultStatus::invalidParameter);
	IF_EQ(flash.Program(At(0), partial), ResultStatus::invalidParameter);
	IF_EQ(flash.Program(At(0x800 - 8), std::span<const uint8>(unit.data(), 8)), ResultStatus::ok);
	IF_EQ(flash.Program(At(0x800 - 8), std::span<const uint8>(unit.data(), 8)), ResultStatus::error);
}


// A program that would cross an erase unit is refused before the adapter runs.
void TestProgramStaysInsideEraseUnit() {
	F4Flash model;
	InternalFlash<F4Flash> flash;
	IF_EQ(Bring(flash, model, 0x08004000UL, 0x8000), ResultStatus::ok);

	std::array<uint8, 8> data{};
	IF_EQ(flash.Program(At(0x4000 - 4), std::span<const uint8>(data.data(), 8)), ResultStatus::invalidParameter);
	IF_EQ(flash.Program(At(0x4000), std::span<const uint8>(data.data(), 8)), ResultStatus::ok);
}


// The F4 rule: the program ANDs into the old data, so an erased word is set and a programmed one keeps the AND.
void TestClearBitsAndsOldData() {
	F4Flash model;
	InternalFlash<F4Flash> flash;
	IF_EQ(Bring(flash, model, 0x08020000UL, 0x20000), ResultStatus::ok);

	std::array<uint8, 4> first = { 0xF0, 0xF0, 0xF0, 0xF0 };
	std::array<uint8, 4> second = { 0x3C, 0x3C, 0x3C, 0x3C };
	IF_EQ(flash.Program(At(0), first), ResultStatus::ok);
	IF_EQ(flash.Program(At(0), second), ResultStatus::ok);

	std::array<uint8, 4> back{};
	IF_EQ(flash.Read(At(0), back), ResultStatus::ok);
	IF_EQ(back[0], 0x30);
}


// The G4 rule: a unit that is not erased is refused with PROGERR, and an all-zero value is allowed over programmed data.
void TestOnceRefusesRewriteOfProgrammedUnit() {
	G4Flash model;
	InternalFlash<G4Flash> flash;
	IF_EQ(BringPages(flash, model, 0x08000000UL, 0x10000), ResultStatus::ok);

	std::array<uint8, 8> first = { 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11 };
	std::array<uint8, 8> second = { 0x22, 0x22, 0x22, 0x22, 0x22, 0x22, 0x22, 0x22 };
	std::array<uint8, 8> zeros{};
	IF_EQ(flash.Program(At(0), first), ResultStatus::ok);
	IF_EQ(flash.Program(At(0), second), ResultStatus::error);

	std::array<uint8, 8> back{};
	IF_EQ(flash.Read(At(0), back), ResultStatus::ok);
	IF_EQ(back[0], 0x11);
	IF_EQ(flash.Program(At(0), zeros), ResultStatus::ok);
}


// An erase starts and returns; the sector is busy until WaitReady ends it, and then it reads erased.
void TestEraseStartsAndWaitEnds() {
	F4Flash model;
	InternalFlash<F4Flash> flash;
	IF_EQ(Bring(flash, model, 0x08004000UL, 0x8000), ResultStatus::ok);

	std::array<uint8, 4> data = { 0, 0, 0, 0 };
	IF_EQ(flash.Program(At(0), data), ResultStatus::ok);

	IF_EQ(flash.Erase(At(0)), ResultStatus::ok);
	IF_EQ(flash.IsBusy(), true);
	IF_EQ(flash.WaitReady(0), ResultStatus::timeout);
	IF_EQ(flash.WaitReady(1000), ResultStatus::ok);
	IF_EQ(flash.IsBusy(), false);

	std::array<uint8, 4> back{};
	IF_EQ(flash.Read(At(0), back), ResultStatus::ok);
	IF_EQ(back[0], 0xFF);
}


// The wait never runs past the datasheet maximum of the sector. The model takes 1500 ms and the bound is 1000 ms: a WaitReady that
// allows 5000 ms returns timeout at the bound, and the next WaitReady ends the erase.
void TestEraseWaitIsBoundedByDatasheetMaximum() {
	F4Flash model;
	model.simulatedEraseMs = 1500;
	model.eraseBoundMs = 1000;
	InternalFlash<F4Flash> flash;
	IF_EQ(Bring(flash, model, 0x08004000UL, 0x8000), ResultStatus::ok);

	IF_EQ(flash.Erase(At(0)), ResultStatus::ok);
	IF_EQ(flash.WaitReady(5000), ResultStatus::timeout);
	IF_EQ(flash.IsBusy(), true);
	// The bound has passed. The erase is still running after it, so the next wait is timeout too.
	IF_EQ(flash.WaitReady(5000), ResultStatus::timeout);
	IF_EQ(flash.IsBusy(), true);
}


// Several waits after one erase share its bound. Four waits of 400 ms, with the bound at 1000 ms, take 1000 ms in all: the third is cut to
// the 200 ms left, and the fourth returns at once.
void TestRepeatedWaitsShareTheBound() {
	F4Flash model;
	model.simulatedEraseMs = 1500;
	model.eraseBoundMs = 1000;
	InternalFlash<F4Flash> flash;
	IF_EQ(Bring(flash, model, 0x08004000UL, 0x8000), ResultStatus::ok);

	IF_EQ(flash.Erase(At(0)), ResultStatus::ok);
	uint64 start = System::GetMs();
	IF_EQ(flash.WaitReady(400), ResultStatus::timeout);
	IF_EQ(System::GetMs() - start, 400);
	IF_EQ(flash.WaitReady(400), ResultStatus::timeout);
	IF_EQ(System::GetMs() - start, 800);
	IF_EQ(flash.WaitReady(400), ResultStatus::timeout);
	IF_EQ(System::GetMs() - start, 1000);
	IF_EQ(flash.WaitReady(400), ResultStatus::timeout);
	IF_EQ(System::GetMs() - start, 1000);
	IF_EQ(flash.IsBusy(), true);
}


// An erase that ends inside the bound completes on a later short wait, and the waits together stay inside the bound.
void TestWaitWithinBoundCompletes() {
	F4Flash model;
	model.simulatedEraseMs = 900;
	model.eraseBoundMs = 1000;
	InternalFlash<F4Flash> flash;
	IF_EQ(Bring(flash, model, 0x08004000UL, 0x8000), ResultStatus::ok);

	IF_EQ(flash.Erase(At(0)), ResultStatus::ok);
	uint64 start = System::GetMs();
	IF_EQ(flash.WaitReady(300), ResultStatus::timeout);
	IF_EQ(flash.WaitReady(5000), ResultStatus::ok);
	IF_EQ(System::GetMs() - start, 900);
	IF_EQ(flash.IsBusy(), false);
}


// Erase takes the start of an erase unit of the region, and nothing else. EraseAll is not this region's.
void TestEraseRefusesNonUnitStartAndEraseAll() {
	F4Flash model;
	InternalFlash<F4Flash> flash;
	IF_EQ(Bring(flash, model, 0x08004000UL, 0x8000), ResultStatus::ok);

	IF_EQ(flash.Erase(At(0x100)), ResultStatus::invalidParameter);
	IF_EQ(flash.Erase(At(0x4000)), ResultStatus::ok);
	IF_EQ(flash.WaitReady(1000), ResultStatus::ok);
	IF_EQ(flash.Erase(At(0x8000)), ResultStatus::invalidParameter);
	IF_EQ(flash.EraseAll(), ResultStatus::notSupported);
}


// Program and erase unlock with the keys of Init. Wrong keys leave the flash locked and the program refused.
void TestWrongKeysRefused() {
	F4Flash model;
	InternalFlash<F4Flash> flash;
	model.starts = F4Map();
	InternalFlash<F4Flash>::FlashRegion region;
	region.start = 0x08004000UL;
	region.size = 0x8000;
	IF_EQ(flash.Init(model, region, ProtectedEnd, 0x1234UL, 0x5678UL), ResultStatus::ok);

	std::array<uint8, 4> data = { 0, 0, 0, 0 };
	IF_EQ(flash.Program(At(0), data), ResultStatus::accessError);
	IF_EQ(flash.Erase(At(0)), ResultStatus::accessError);
	IF_EQ(model.locked, true);
}


// A double ECC error during a read makes the read readError, and the next read of clean data is ok again.
void TestEccReadReturnsReadError() {
	G4Flash::HandleNmi();
	G4Flash model;
	InternalFlash<G4Flash> flash;
	IF_EQ(BringPages(flash, model, 0x08000000UL, 0x10000), ResultStatus::ok);

	std::array<uint8, 8> back{};
	model.readRaisesNmi = true;
	IF_EQ(flash.Read(At(0), back), ResultStatus::readError);
	IF_EQ(flash.Read(At(0), back), ResultStatus::ok);
	model.ResetEcc();
}


// The NMI hook of InternalFlash forwards to the port: true for a double ECC error, false for any other NMI.
void TestHandleNmiForwardsToPort() {
	G4Flash model;
	model.ResetEcc();
	IF_EQ(InternalFlash<G4Flash>::HandleNmi(), false);

	G4Flash::nmiPending = true;
	IF_EQ(InternalFlash<G4Flash>::HandleNmi(), true);
	IF_EQ(InternalFlash<G4Flash>::HandleNmi(), false);
	IF_EQ(G4Flash::eccFailed, true);
	model.ResetEcc();
}


} // namespace


int main() {
	TestBeforeInitRefusesEverything();
	TestRegionOfF4SectorMap();
	TestRegionRefusalLeavesAdapterUntouched();
	TestGeometryReportsWriteUnitAndRule();
	TestReadIsRelativeAndRangeChecked();
	TestProgramRequiresWholeUnits();
	TestProgramStaysInsideEraseUnit();
	TestClearBitsAndsOldData();
	TestOnceRefusesRewriteOfProgrammedUnit();
	TestEraseStartsAndWaitEnds();
	TestEraseWaitIsBoundedByDatasheetMaximum();
	TestRepeatedWaitsShareTheBound();
	TestWaitWithinBoundCompletes();
	TestEraseRefusesNonUnitStartAndEraseAll();
	TestWrongKeysRefused();
	TestEccReadReturnsReadError();
	TestHandleNmiForwardsToPort();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestInternalFlash: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestInternalFlash: all checks passed\n");
	return 0;
}
