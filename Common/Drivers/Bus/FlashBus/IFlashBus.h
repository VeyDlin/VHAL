#pragma once
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <span>


// The line width of one phase of a transaction.
enum class FlashLines : uint8 {
	single = 1,
	dual = 2,
	quad = 4,
	octal = 8
};


// One transaction on a serial flash bus. An absent phase has zero bytes, zero cycles, or lines = single with no bytes.
struct FlashTransaction {
	uint8 opcode = 0;
	FlashLines opcodeLines = FlashLines::single;
	uint32 address = 0;                 // The address, first byte in the top bits of the bytes sent. On NOR it is a byte address.
	uint8 addressBytes = 0;             // 0 to 4: how many address bytes the bus sends. The byte with the highest address bits goes out first.
	                                    // One and two bytes serve the 25xx EEPROM family. The address must fit the bytes it is sent in.
	FlashLines addressLines = FlashLines::single;
	uint8 alternateBytes = 0;           // Mode bytes sent after the address: 0 (none) to 4.
	uint32 alternate = 0;               // The mode bytes, first byte in the top bits (bits 31 to 24).
	FlashLines alternateLines = FlashLines::single;
	uint8 dummyCycles = 0;              // Clocks with the data lines idle.
	FlashLines dataLines = FlashLines::single;
	bool dtr = false;                   // Double data rate for the address and data phases (single data rate when false).
	uint8 chip = 0;                     // The chip select to use, 0 to ChipCount() - 1. The bus selects that chip around the transaction.
	uint32 maxClockHz = 0;              // The highest clock the transaction may run at. Zero means no limit. A bus whose clock is above
	                                    // it runs the transaction at this limit, then restores its clock.
};


// The memory bus under a serial flash chip driver. A plain SPI bus implements it with single lines and chip select by its adapter;
// a quad or octal bus implements it with the wider lines. The chip driver never sees the pins.
//
// Results: a transaction the bus cannot carry returns notSupported before a byte is sent. A chip index at or above ChipCount()
// returns invalidParameter. An address that does not fit the address bytes returns invalidParameter.
class IFlashBus {
public:
	// Maximum line width and double data rate the bus can run. The chip driver checks a transaction against them.
	virtual FlashLines MaxLines() const = 0;
	virtual bool SupportsDtr() const = 0;


	// Number of chips the bus can select. A plain SPI bus has one.
	virtual uint32 ChipCount() const = 0;


	// True when the bus can run a transaction at its maxClockHz. A bus that cannot set its clock returns false, and then a transaction
	// with a limit returns notSupported.
	virtual bool CanLimitClock() const = 0;


	// Sends a command with no data (write enable, erase, reset).
	virtual ResultStatus Command(const FlashTransaction& transaction) = 0;


	// Sends a command with a write of data.
	virtual ResultStatus Write(const FlashTransaction& transaction, std::span<const uint8> data) = 0;


	// Sends a command and reads data.size() bytes.
	virtual ResultStatus Read(const FlashTransaction& transaction, std::span<uint8> data) = 0;


protected:
	// Not deleted through the base: the destructor is protected and non-virtual, so no deleting destructor (and no heap free) is linked
	// into a program that never deletes a flash bus through its base.
	~IFlashBus() = default;
};
