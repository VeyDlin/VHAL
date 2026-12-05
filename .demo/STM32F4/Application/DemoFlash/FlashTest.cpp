#include <DemoFlash/FlashTest.h>
#include <Adapter/Port/STM32/F4/FLASHAdapterF4.h>
#include <Drivers/Memory/RawFlash/InternalFlash.h>
#include <array>
#include <cstddef>
#include <span>


// The image is in flash from the load address of .data, _sidata, for the size of .data (STM32F411XE_FLASH.ld). Its end is
// read at run time: the script's FLASH region is the whole 512 KB, so nothing else keeps the code out of sector 5.
extern "C" uint8 _sidata;
extern "C" uint8 _sdata;
extern "C" uint8 _edata;


namespace DemoFlash {
	namespace {
		// The F411 sector map (RM0383 section 3.3, Table 4): sectors 0 to 3 are 16 KiB, sector 4 is 64 KiB,
		// and sectors 5 to 7 are 128 KiB each. Sector 5 starts at 0x08020000, so the code image has to end below it.
		constexpr uint32 CodeEnd = 0x08020000UL;
		constexpr uint32 CheckedSector = 5;
		constexpr uint32 RegionStart = 0x08020000UL;
		constexpr uint32 RegionSize = 0x60000UL;
		constexpr uint32 CodeRegionStart = 0x08010000UL;
		constexpr std::size_t PatternBytes = 4096;
		constexpr uint32 PatternMultiplier = 37;
		constexpr uint32 PatternIncrement = 11;

		// The unlock keys of the flash control register (RM0383 section 3.5.1). They are protected in the adapter, so they are given here.
		constexpr uint32 Key1 = 0x45670123UL;
		constexpr uint32 Key2 = 0xCDEF89ABUL;

		// The datasheet maximum of a 128 KiB sector erase at x32 is 2000 ms (STM32F411 datasheet DS10314, erase time table). The adapter
		// caps the wait at the same bound, so this only sets how long the check is willing to wait.
		constexpr uint32 SectorEraseWaitMs = 2000;

		using InternalFlashF4 = InternalFlash<FLASHAdapterF4>;
		using FlashRegion = InternalFlashF4::FlashRegion;

		FLASHAdapterF4 flashAdapter;
		InternalFlashF4 internalFlash;
		std::array<uint8, PatternBytes> pattern{};
		std::array<uint8, PatternBytes> readBack{};


		// The check of each step. It writes one line, and returns false when the step failed.
		bool Step(Print& out, const char* name, ResultStatus status) {
			if (status != ResultStatus::ok) {
				out.Write("flash FAIL: ");
				out.WriteLine(name);
				return false;
			}

			return true;
		}


		void FillPattern() {
			for (std::size_t index = 0; index < PatternBytes; index++) {
				pattern[index] = static_cast<uint8>((index * PatternMultiplier + PatternIncrement) & 0xFF);
			}
		}
	}


	ResultStatus Run(Print& out) {
		// The guard: the image, as loaded, must end at or below sector 5. Nothing is erased when it does not.
		uint32 imageStart = static_cast<uint32>(reinterpret_cast<uintptr_t>(&_sidata));
		uint32 dataSize = static_cast<uint32>(reinterpret_cast<uintptr_t>(&_edata) - reinterpret_cast<uintptr_t>(&_sdata));
		uint32 imageEnd = imageStart + dataSize;
		if (!flashAdapter.EndsBelowSector(imageEnd, CheckedSector)) {
			out.WriteLine("flash FAIL: the image reaches sector 5, nothing erased");
			return ResultStatus::ok;
		}

		// The board's VDD is 3.3 V, so the PSIZE is x32 (RM0383 section 3.5.2 Table 6). The F4 adapter refuses Init without it.
		FLASHAdapterF4::Parameters supply = flashAdapter.GetParameters();
		supply.supplyMv = 3300;
		if (!Step(out, "supply", flashAdapter.SetParameters(supply))) {
			return ResultStatus::ok;
		}

		// A region that starts in the code is refused before the adapter is touched.
		FlashRegion codeRegion{ CodeRegionStart, RegionSize };
		if (internalFlash.Init(flashAdapter, codeRegion, CodeEnd, Key1, Key2) == ResultStatus::ok) {
			out.WriteLine("flash FAIL: a region in the code was accepted");
			return ResultStatus::ok;
		}

		if (!Step(out, "init", internalFlash.Init(flashAdapter, { RegionStart, RegionSize }, CodeEnd, Key1, Key2))) {
			return ResultStatus::ok;
		}

		RawFlashGeometry geometry = internalFlash.GetGeometry();
		out.Write("flash sectors 5-7: erase unit ");
		out.WriteLine(geometry.eraseSize == 0x20000 ? "128 KiB" : "other");

		if (!Step(out, "erase sector 5", internalFlash.Erase(RawFlashAddress{ 0, 0 }))) {
			return ResultStatus::ok;
		}

		if (!Step(out, "wait for erase", internalFlash.WaitReady(SectorEraseWaitMs))) {
			return ResultStatus::ok;
		}

		if (!Step(out, "read blank", internalFlash.Read(RawFlashAddress{ 0, 0 }, std::span<uint8>(readBack)))) {
			return ResultStatus::ok;
		}

		for (uint8 value : readBack) {
			if (value != 0xFF) {
				out.WriteLine("flash FAIL: sector 5 is not blank after erase");
				return ResultStatus::ok;
			}
		}

		FillPattern();

		if (!Step(out, "program 4 KiB", internalFlash.Program(RawFlashAddress{ 0, 0 }, std::span<const uint8>(pattern)))) {
			return ResultStatus::ok;
		}

		if (!Step(out, "read back", internalFlash.Read(RawFlashAddress{ 0, 0 }, std::span<uint8>(readBack)))) {
			return ResultStatus::ok;
		}

		for (std::size_t index = 0; index < PatternBytes; index++) {
			if (readBack[index] != pattern[index]) {
				out.WriteLine("flash FAIL: read back differs from the pattern");
				return ResultStatus::ok;
			}
		}

		if (!Step(out, "erase sector 5 again", internalFlash.Erase(RawFlashAddress{ 0, 0 }))) {
			return ResultStatus::ok;
		}

		if (!Step(out, "wait for final erase", internalFlash.WaitReady(SectorEraseWaitMs))) {
			return ResultStatus::ok;
		}

		out.WriteLine("flash sector 5 4 KiB pattern: PASS");
		return ResultStatus::ok;
	}
}
