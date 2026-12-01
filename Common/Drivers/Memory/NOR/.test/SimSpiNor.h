#pragma once
#include <VHAL.h>
#include <array>
#include <cstddef>
#include <span>
#include <vector>


// A host model of a serial NOR chip, on the window interface of the SPI fake: Continuous(true) opens a chip-select window,
// WriteArray and ReadArray move bytes in it, and Continuous(false) closes it. The model parses the bytes as the chip does, and it
// enforces the rules of the design (section 8.1). A breach is counted and has no effect on the array, so a test asserts that the
// driver caused none. Busy times run on the simulated clock (VhalSim).
//
// Fixture values come from the test, not from a datasheet: the program time is a test value, because the extract's tPP is blank.
// The erase times of Typical() and Maximum() are the W25Q128JV AC table (read, sources.md).


struct SimNorTiming {
	uint32 programMs = 3;               // Test value (tPP is not in the extract).
	uint32 sectorEraseMs = 0;           // 4 KB erase (0x20).
	uint32 block32EraseMs = 0;          // 32 KB erase (0x52).
	uint32 block64EraseMs = 0;          // 64 KB erase (0xD8).
	uint32 chipEraseMs = 0;             // Chip erase (0xC7, 0x60).


	// The typical erase times of the W25Q128JV AC table (tSE, tBE1, tBE2, tCE).
	static SimNorTiming Typical() {
		SimNorTiming timing;
		timing.sectorEraseMs = 45;
		timing.block32EraseMs = 120;
		timing.block64EraseMs = 150;
		timing.chipEraseMs = 40000;
		return timing;
	}


	// The maximum erase times of the W25Q128JV AC table.
	static SimNorTiming Maximum() {
		SimNorTiming timing;
		timing.sectorEraseMs = 400;
		timing.block32EraseMs = 1600;
		timing.block64EraseMs = 2000;
		timing.chipEraseMs = 200000;
		return timing;
	}
};


// What a fixture is: the capacity, the JEDEC ID bytes (9Fh), the device ID (ABh), and the timing.
struct SimNorFixture {
	uint32 capacity = 0;
	std::array<uint8, 3> jedecId{};
	uint8 deviceId = 0;
	SimNorTiming timing{};
};


// The counts of the breaches and the accepted commands.
struct SimNorCounters {
	uint32 commands = 0;
	uint32 ignoredWhileBusy = 0;
	uint32 ignoredPowerDown = 0;
	uint32 writeWithoutWel = 0;
	uint32 misalignedErase = 0;
	uint32 incompleteCommand = 0;
	uint32 addressBeyondCapacity = 0;
	uint32 threeByteAboveSixteenMb = 0;
	uint32 modeCommands = 0;
	uint32 unknownCommands = 0;
	uint32 programs = 0;
	uint32 sectorErases = 0;
	uint32 block32Erases = 0;
	uint32 block64Erases = 0;
	uint32 chipErases = 0;
	uint32 resets = 0;
	uint32 reads = 0;
};


class SimSpiNor {
private:
	enum class Kind : uint8 {
		None,
		Status,
		JedecId,
		ReleaseId,
		Read,
		Program,
		SectorErase,
		Block32Erase,
		Block64Erase,
		ChipErase
	};

	static constexpr uint32 sixteenMb = 16u * 1024u * 1024u;
	static constexpr uint32 pageBytes = 256;

	SimNorFixture fixture;
	std::vector<uint8> array;
	SimNorCounters counters;

	bool windowOpen = false;
	bool opcodeSeen = false;
	bool refused = false;
	bool wel = false;
	bool powerDown = false;
	bool resetArmed = false;
	uint64 busyUntilMs = 0;

	Kind kind = Kind::None;
	uint8 opcode = 0;
	uint32 addressValue = 0;
	uint32 addressBytesLeft = 0;
	uint32 dummyBytesLeft = 0;
	uint32 effectiveAddress = 0;
	uint32 readColumn = 0;
	uint32 programColumn = 0;
	uint32 programBase = 0;
	uint32 programmedBytes = 0;
	uint32 idIndex = 0;


public:
	explicit SimSpiNor(SimNorFixture chip) : fixture(chip), array(chip.capacity, static_cast<uint8>(0xFF)) {
	}


	// The chip-select window. Continuous(true) opens it, and Continuous(false) closes it and carries out the command.
	void Continuous(bool enable) {
		if (enable) {
			StartWindow();
			return;
		}

		EndWindow();
	}


	template<typename DataType>
	ResultStatus WriteArray(const DataType* buffer, uint32 size) {
		for (uint32 index = 0; index < size; index++) {
			WriteByte(static_cast<uint8>(buffer[index]));
		}
		return ResultStatus::ok;
	}


	template<typename DataType>
	ResultStatus ReadArray(DataType* buffer, uint32 size) {
		for (uint32 index = 0; index < size; index++) {
			buffer[index] = static_cast<DataType>(ReadByte());
		}
		return ResultStatus::ok;
	}


	// The model's state, for the tests.
	const SimNorCounters& Counters() const {
		return counters;
	}


	std::span<const uint8> Array() const {
		return std::span<const uint8>(array.data(), array.size());
	}


	bool IsBusy() const {
		return System::GetMs() < busyUntilMs;
	}


	bool IsWriteEnabled() const {
		return wel;
	}


	void ClearCounters() {
		counters = SimNorCounters();
	}


private:
	uint8 Status1() const {
		uint8 status = 0;
		if (IsBusy()) {
			status = static_cast<uint8>(status | 0x01);
		}
		if (wel) {
			status = static_cast<uint8>(status | 0x02);
		}
		return status;
	}


	void StartWindow() {
		windowOpen = true;
		opcodeSeen = false;
		refused = false;
		kind = Kind::None;
		opcode = 0;
		addressValue = 0;
		addressBytesLeft = 0;
		dummyBytesLeft = 0;
		effectiveAddress = 0;
		readColumn = 0;
		programColumn = 0;
		programBase = 0;
		programmedBytes = 0;
		idIndex = 0;
	}


	void EndWindow() {
		if (windowOpen && opcodeSeen && !refused) {
			Finish();
		}
		windowOpen = false;
		opcodeSeen = false;
		kind = Kind::None;
	}


	// The first byte of a window is the opcode. The rules that refuse a command are checked here, before any byte of it has effect.
	void StartCommand(uint8 value) {
		counters.commands++;
		opcode = value;
		opcodeSeen = true;

		if (powerDown && value != 0xAB) {
			counters.ignoredPowerDown++;
			refused = true;
			return;
		}

		if (IsBusy() && value != 0x05) {
			counters.ignoredWhileBusy++;
			refused = true;
			return;
		}

		if (resetArmed && value != 0x99) {
			resetArmed = false;
		}

		switch (value) {
			case 0x06:
				wel = true;
				break;

			case 0x04:
				wel = false;
				break;

			case 0x05:
				kind = Kind::Status;
				break;

			case 0x9F:
				kind = Kind::JedecId;
				break;

			case 0xAB:
				powerDown = false;
				kind = Kind::ReleaseId;
				break;

			case 0xB9:
				powerDown = true;
				break;

			case 0x66:
				resetArmed = true;
				break;

			case 0x99:
				if (resetArmed) {
					resetArmed = false;
					wel = false;
					counters.resets++;
				} else {
					counters.unknownCommands++;
				}
				break;

			case 0xB7:
			case 0xE9:
			case 0xC5:
				counters.modeCommands++;
				break;

			case 0x03:
				StartAddressed(Kind::Read, 0);
				break;

			case 0x0B:
				StartAddressed(Kind::Read, 1);
				break;

			case 0x02:
				StartAddressed(Kind::Program, 0);
				break;

			case 0x20:
				StartAddressed(Kind::SectorErase, 0);
				break;

			case 0x52:
				StartAddressed(Kind::Block32Erase, 0);
				break;

			case 0xD8:
				StartAddressed(Kind::Block64Erase, 0);
				break;

			case 0xC7:
			case 0x60:
				StartWriteWithoutAddress(Kind::ChipErase);
				break;

			default:
				counters.unknownCommands++;
				break;
		}
	}


	// A command with a 3-byte address, and optionally one dummy byte (fast read). A write command needs write enable.
	void StartAddressed(Kind commandKind, uint32 dummyBytes) {
		kind = commandKind;
		addressBytesLeft = 3;
		dummyBytesLeft = dummyBytes;

		if (IsWriteKind(commandKind) && !wel) {
			counters.writeWithoutWel++;
			refused = true;
		}

		if (fixture.capacity > sixteenMb) {
			counters.threeByteAboveSixteenMb++;
		}
	}


	void StartWriteWithoutAddress(Kind commandKind) {
		kind = commandKind;

		if (!wel) {
			counters.writeWithoutWel++;
			refused = true;
		}
	}


	static bool IsWriteKind(Kind commandKind) {
		return commandKind == Kind::Program || commandKind == Kind::SectorErase || commandKind == Kind::Block32Erase ||
			commandKind == Kind::Block64Erase || commandKind == Kind::ChipErase;
	}


	// A byte the driver writes after the opcode: the address, the dummy clock, then the data of a program.
	void WriteByte(uint8 value) {
		if (!windowOpen) {
			return;
		}

		if (!opcodeSeen) {
			StartCommand(value);
			return;
		}

		if (refused) {
			return;
		}

		if (addressBytesLeft > 0) {
			addressValue = (addressValue << 8) | value;
			addressBytesLeft--;
			if (addressBytesLeft == 0) {
				AddressComplete();
			}
			return;
		}

		if (dummyBytesLeft > 0) {
			dummyBytesLeft--;
			return;
		}

		if (kind == Kind::Program) {
			ProgramByte(value);
		}
	}


	// The address is complete. A 3-byte address on a part above 16 MB reaches only the lower 16 MB, and an address past the
	// capacity of a part up to 16 MB is refused.
	void AddressComplete() {
		uint32 reach = addressValue;
		if (fixture.capacity > sixteenMb) {
			reach = addressValue & 0x00FFFFFFu;
		} else if (addressValue >= fixture.capacity) {
			counters.addressBeyondCapacity++;
			refused = true;
			return;
		}

		effectiveAddress = reach;
		readColumn = reach;
		programBase = reach & ~(pageBytes - 1);
		programColumn = reach & (pageBytes - 1);

		if (kind == Kind::Read) {
			counters.reads++;
		}
	}


	// Programming clears bits only: the byte is ANDed into the array, and the column wraps at the page end.
	void ProgramByte(uint8 value) {
		array[programBase + programColumn] = static_cast<uint8>(array[programBase + programColumn] & value);
		programColumn = (programColumn + 1) & (pageBytes - 1);
		programmedBytes++;
	}


	uint8 ReadByte() {
		if (!windowOpen || !opcodeSeen || refused) {
			return 0xFF;
		}

		switch (kind) {
			case Kind::Status:
				return Status1();

			case Kind::JedecId: {
				uint8 value = fixture.jedecId[idIndex % 3];
				idIndex++;
				return value;
			}

			case Kind::ReleaseId:
				return fixture.deviceId;

			case Kind::Read: {
				if (addressBytesLeft > 0 || dummyBytesLeft > 0) {
					return 0xFF;
				}
				uint8 value = array[readColumn];
				readColumn = (readColumn + 1) % fixture.capacity;
				return value;
			}

			default:
				return 0xFF;
		}
	}


	// The window is closed. A command that was accepted and has its whole address is carried out now, as the chip does at the
	// chip-select rise.
	void Finish() {
		if (kind == Kind::Program) {
			if (addressBytesLeft > 0) {
				counters.incompleteCommand++;
				return;
			}
			if (programmedBytes > 0) {
				counters.programs++;
				wel = false;
				StartBusy(fixture.timing.programMs);
			}
			return;
		}

		if (kind == Kind::SectorErase || kind == Kind::Block32Erase || kind == Kind::Block64Erase) {
			if (addressBytesLeft > 0) {
				counters.incompleteCommand++;
				return;
			}
			FinishErase();
			return;
		}

		if (kind == Kind::ChipErase) {
			for (uint8& value : array) {
				value = 0xFF;
			}
			counters.chipErases++;
			wel = false;
			StartBusy(fixture.timing.chipEraseMs);
		}
	}


	// An erase unit must start at its own boundary, so a misaligned address is refused and counted, with no effect.
	void FinishErase() {
		uint32 unitBytes = EraseUnitBytes(kind);

		if (addressValue % unitBytes != 0) {
			counters.misalignedErase++;
			return;
		}

		for (uint32 index = 0; index < unitBytes; index++) {
			array[effectiveAddress + index] = 0xFF;
		}

		wel = false;

		if (kind == Kind::SectorErase) {
			counters.sectorErases++;
			StartBusy(fixture.timing.sectorEraseMs);
		} else if (kind == Kind::Block32Erase) {
			counters.block32Erases++;
			StartBusy(fixture.timing.block32EraseMs);
		} else {
			counters.block64Erases++;
			StartBusy(fixture.timing.block64EraseMs);
		}
	}


	static uint32 EraseUnitBytes(Kind commandKind) {
		if (commandKind == Kind::SectorErase) {
			return 4096;
		}
		if (commandKind == Kind::Block32Erase) {
			return 32768;
		}
		return 65536;
	}


	void StartBusy(uint32 durationMs) {
		busyUntilMs = System::GetMs() + durationMs;
	}
};
