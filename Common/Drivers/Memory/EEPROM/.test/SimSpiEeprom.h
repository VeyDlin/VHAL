#pragma once
#include <VHAL.h>
#include <Utilities/Result/Result.h>
#include <array>
#include <cstddef>
#include <vector>


// A host model of a serial EEPROM of the 25xx and M95 families, on the window interface of the SPI fake (as SimSpiNor.h):
// Continuous(true) opens a chip-select window, WriteArray and ReadArray move bytes in it, and Continuous(false) closes it and
// carries out the command. The model follows the datasheets:
//   - WREN sets the write enable latch (WEL). WRITE and WRSR need WEL, and WEL clears after each of them (25AA040A/25LC040A 3.3,
//     25AA256/25LC256 3.3 and 3.6, M95M02E-F 5.3 and 5.6).
//   - A WRITE or WRSR starts its write cycle at the rising edge of CS and lasts writeCycleMs on the simulated clock. While it runs,
//     RDSR answers with WIP set, and the other commands are ignored (a breach is counted).
//   - WRITE rolls over inside its page: a byte past the page end is written at the page start (25AA040A 3.3, 25LC256 3.3,
//     M95M02E-F 5.6).
//   - A write that reaches a block-protected byte is discarded and changes nothing (M95M02E-F 5.6, Table 2).
//   - WRSR is discarded while the write-protect enable bit (bit 7) is set and the W pin is low (25xx256 Table 5-1 and
//     M95M02E-F "SRWD bit and W input signal"). The model has no pin, so the test sets writeProtectPinLow.
//   - WRITE and WRSR change only the bits they name: WRSR keeps bits 6 to 4 and 1 to 0 (25xx040A Table 3-2, M95M02E-F Figure 7).
// A breach has no effect on the array, so a test asserts that the driver caused none.
//
// The fixture is what the test says the chip is. The part files of EEPROM/IC are checked against the same numbers in the test.


struct SimSpiEepromFixture {
	uint32 capacity = 0;
	uint32 pageBytes = 0;
	uint8 addressBytes = 0;
	bool addressBit8InOpcode = false;       // The 25xx040 family: A8 is bit 3 of the READ and WRITE opcodes.
	uint64 writeCycleMs = 0;                // The write cycle of WRITE and WRSR, on the simulated clock.
	std::array<uint32, 4> protectedStart{}; // The first protected byte for each BP1:BP0 code; capacity when none.
	uint32 maxClockHz = 0;                  // The highest clock of the supply range the test runs the model at.
	bool reportsClock = true;               // False: the adapter reports no clock, so the bus cannot limit the clock.
	uint32 startClockHz = 50000000;         // The bus clock before any limit.
};


class SimSpiEeprom {
public:
	std::vector<uint8> array;
	uint8 statusNv = 0;                    // Bit 7 (write-protect enable) and bits 3:2 (BP1:BP0). Bits 6 to 4 and 1 to 0 are not stored.
	bool wel = false;
	bool writeProtectPinLow = false;       // The W or WP pin. Low, and with bit 7 set, WRSR is discarded.

	// Every count is a breach or an event that a test asserts on. Windows counts every chip-select window of the bus.
	uint32 windows = 0;
	uint32 writeCycles = 0;
	uint32 pageWrites = 0;
	uint32 statusWrites = 0;
	uint32 statusReads = 0;
	uint32 ignoredWhileBusy = 0;
	uint32 writeWithoutWel = 0;
	uint32 protectedWrites = 0;
	uint32 blockedStatusWrites = 0;
	uint32 readsWhileBusy = 0;
	uint32 unknownCommands = 0;
	uint32 windowsAboveMaxClock = 0;
	uint32 setClockCalls = 0;
	uint8 lastOpcode = 0;
	uint8 lastAddressBytes = 0;
	uint32 lastAddress = 0;
	uint32 lastWindowClockHz = 0;


private:
	enum class Kind {
		none,
		read,
		write,
		writeEnable,
		writeDisable,
		readStatus,
		writeStatus
	};


	SimSpiEepromFixture fixture;
	Kind kind = Kind::none;
	bool opcodeSeen = false;
	bool addressBit8 = false;
	uint32 addressLeft = 0;
	uint32 address = 0;
	uint32 readPointer = 0;
	std::vector<uint8> data;
	uint64 busyUntilMs = 0;
	uint32 clockHz = 0;


public:
	explicit SimSpiEeprom(SimSpiEepromFixture chip):
		array(chip.capacity, static_cast<uint8>(0xFF)),
		fixture(chip),
		clockHz(chip.startClockHz)
	{

	}


	// The clock the adapter reports: zero when the fixture reports none, which makes the bus refuse a clock limit.
	uint32 ClockHz() const {
		return fixture.reportsClock ? clockHz : 0;
	}


	Result<uint32> SetClock(uint32 hz) {
		setClockCalls++;
		clockHz = hz;
		return Ok<uint32>(clockHz);
	}


	// True while a write cycle runs on the simulated clock.
	bool Busy() const {
		return System::GetMs() < busyUntilMs;
	}


	// The status register as RDSR returns it: WIP, WEL and the stored bits.
	uint8 StatusValue() const {
		uint8 value = static_cast<uint8>(statusNv & 0x8C);
		if (wel) {
			value = static_cast<uint8>(value | 0x02);
		}

		if (Busy()) {
			value = static_cast<uint8>(value | 0x01);
		}

		return value;
	}


	// The first protected byte of the current block protect code.
	uint32 ProtectedStart() const {
		return fixture.protectedStart[(statusNv >> 2) & 0x03];
	}


	void Continuous(bool enable) {
		if (enable) {
			windows++;
			lastWindowClockHz = clockHz;
			if (clockHz > fixture.maxClockHz) {
				windowsAboveMaxClock++;
			}

			opcodeSeen = false;
			kind = Kind::none;
			addressLeft = 0;
			address = 0;
			addressBit8 = false;
			data.clear();
			return;
		}

		Commit();
	}


	ResultStatus WriteArray(const uint8* buffer, uint32 size) {
		for (uint32 index = 0; index < size; index++) {
			Accept(buffer[index]);
		}

		return ResultStatus::ok;
	}


	ResultStatus ReadArray(uint8* buffer, uint32 size) {
		for (uint32 index = 0; index < size; index++) {
			if (kind == Kind::readStatus) {
				buffer[index] = StatusValue();
			} else if (kind == Kind::read) {
				if (Busy()) {
					readsWhileBusy++;
					buffer[index] = 0xFF;
				} else {
					buffer[index] = array[readPointer];
					readPointer = (readPointer + 1) % fixture.capacity;
				}
			} else {
				buffer[index] = 0xFF;
			}
		}

		return ResultStatus::ok;
	}


private:
	// The opcode of a window is its first byte. The address follows it, then the data of a write.
	void Accept(uint8 byte) {
		if (!opcodeSeen) {
			opcodeSeen = true;
			Decode(byte);
			return;
		}

		if (addressLeft > 0) {
			address = (address << 8) | byte;
			addressLeft--;
			if (addressLeft == 0) {
				if (addressBit8) {
					address |= 0x100;
				}

				lastAddress = address;
				readPointer = address % fixture.capacity;
			}

			return;
		}

		if (kind == Kind::write || kind == Kind::writeStatus) {
			data.push_back(byte);
		}
	}


	void Decode(uint8 opcode) {
		uint8 base = opcode;
		addressBit8 = false;

		if (fixture.addressBit8InOpcode && ((opcode & 0xF7) == 0x03 || (opcode & 0xF7) == 0x02)) {
			base = static_cast<uint8>(opcode & 0xF7);
			addressBit8 = (opcode & 0x08) != 0;
		}

		switch (base) {
			case 0x03:
				kind = Kind::read;
				addressLeft = fixture.addressBytes;
				lastOpcode = opcode;
				lastAddressBytes = fixture.addressBytes;
				break;

			case 0x02:
				kind = Kind::write;
				addressLeft = fixture.addressBytes;
				lastOpcode = opcode;
				lastAddressBytes = fixture.addressBytes;
				break;

			case 0x06:
				kind = Kind::writeEnable;
				break;

			case 0x04:
				kind = Kind::writeDisable;
				break;

			case 0x05:
				kind = Kind::readStatus;
				statusReads++;
				break;

			case 0x01:
				kind = Kind::writeStatus;
				break;

			default:
				kind = Kind::none;
				unknownCommands++;
				break;
		}
	}


	// The command runs at the rising edge of CS.
	void Commit() {
		switch (kind) {
			case Kind::writeEnable:
				if (Busy()) {
					ignoredWhileBusy++;
				} else {
					wel = true;
				}
				break;

			case Kind::writeDisable:
				wel = false;
				break;

			case Kind::write:
				CommitWrite();
				break;

			case Kind::writeStatus:
				CommitStatus();
				break;

			default:
				break;
		}

		kind = Kind::none;
	}


	void CommitWrite() {
		if (data.empty()) {
			return;
		}

		if (Busy()) {
			ignoredWhileBusy++;
			return;
		}

		if (!wel) {
			writeWithoutWel++;
			return;
		}

		wel = false;
		uint64 last = static_cast<uint64>(address) + data.size() - 1;
		if (last >= ProtectedStart()) {
			protectedWrites++;
			return;
		}

		uint32 pageStart = (address / fixture.pageBytes) * fixture.pageBytes;
		uint32 offset = address % fixture.pageBytes;
		for (std::size_t index = 0; index < data.size(); index++) {
			uint32 target = pageStart + ((offset + static_cast<uint32>(index)) % fixture.pageBytes);
			array[target] = data[index];
		}

		pageWrites++;
		StartWriteCycle();
	}


	void CommitStatus() {
		if (data.empty()) {
			return;
		}

		if (Busy()) {
			ignoredWhileBusy++;
			return;
		}

		if (!wel) {
			writeWithoutWel++;
			return;
		}

		wel = false;
		if (writeProtectPinLow && (statusNv & 0x80) != 0) {
			blockedStatusWrites++;
			return;
		}

		statusNv = static_cast<uint8>((statusNv & 0x73) | (data[0] & 0x8C));
		statusWrites++;
		StartWriteCycle();
	}


	void StartWriteCycle() {
		busyUntilMs = System::GetMs() + fixture.writeCycleMs;
		writeCycles++;
	}
};
