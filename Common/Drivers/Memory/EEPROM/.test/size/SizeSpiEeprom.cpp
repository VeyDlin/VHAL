#include <Drivers/Bus/FlashBus/IFlashBus.h>
#include <Drivers/Memory/EEPROM/SpiEeprom.h>
#include <Drivers/Memory/EEPROM/IC/Microchip25xx256.h>
#include <Drivers/Memory/RandomAccess/IRandomAccessMemory.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <span>

// The SPI EEPROM driver alone, through the random-access memory contract, over a memory bus that does nothing: a read and a write, so
// the range check, the page split, the status polls and the virtual calls of the interface stay in the image.


// The memory bus of a probe: each call returns ok, and a read fills its buffer with 0xFF.
class SizeFlashBus : public IFlashBus {
public:
	FlashLines MaxLines() const override {
		return FlashLines::single;
	}


	bool SupportsDtr() const override {
		return false;
	}


	uint32 ChipCount() const override {
		return 1;
	}


	bool CanLimitClock() const override {
		return true;
	}


	ResultStatus Command(const FlashTransaction& transaction) override {
		(void)transaction;
		return ResultStatus::ok;
	}


	ResultStatus Write(const FlashTransaction& transaction, std::span<const uint8> data) override {
		(void)transaction;
		(void)data;
		return ResultStatus::ok;
	}


	ResultStatus Read(const FlashTransaction& transaction, std::span<uint8> data) override {
		(void)transaction;
		for (std::size_t index = 0; index < data.size(); index++) {
			data[index] = 0xFF;
		}

		return ResultStatus::ok;
	}
};


uint64 SizeRun(const uint8* data, std::size_t length) {
	SizeFlashBus bus;
	EEPROM::SpiEeprom::Config config{ .part = &SpiEepromIC::Microchip25xx256, .supplyMilliVolts = 4500, .clockHz = 10000000 };
	EEPROM::SpiEeprom eeprom(bus, config);
	IRandomAccessMemory &memory = eeprom;

	uint8 buffer[16] = {};
	uint64 sum = static_cast<uint64>(memory.Read(0, std::span<uint8>(buffer, 16))) + length;
	sum += static_cast<uint64>(memory.Write(16, std::span<const uint8>(data, 16)));
	return sum;
}
