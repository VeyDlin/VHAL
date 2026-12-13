#pragma once
#include <VHAL.h>
#include <Utilities/Result/Result.h>
#include <array>
#include <cstddef>
#include <span>
#include <vector>


// A host model of a serial NOR chip, on the window interface of the SPI fake: Continuous(true) opens a chip-select window,
// WriteArray and ReadArray move bytes in it, and Continuous(false) closes it. The model parses the bytes as the chip does, and it
// enforces the rules of the design (section 8.1). A breach is counted and has no effect on the array, so a test asserts that the
// driver caused none. Busy times run on the simulated clock (VhalSim). The JEDEC ID is a fixture. The SFDP space (5Ah, rule 9) is
// the fixture's sfdp bytes: a 3-byte address, one dummy byte (eight clocks), then the bytes from the address, FFh past their end.
//
// A stacked part (dieCount above 1) has equal dies. The active die is the one the last C2h selected (die 0 after power-up and
// after a reset); a command's address is inside the active die, and the array holds each die in order. A breach of the die
// rule is an access that no C2h preceded (accessWithoutDieSelect).
//
// The erase times of Typical() and Maximum() and the page program time are the W25Q128JV Rev I AC table (9.6, read in this
// track, sources.md). A test that needs another time sets the field.


struct SimNorTiming {
	uint32 programMs = 3;               // Page program maximum (tPP, 9.6).
	uint32 writeStatusMs = 15;          // Status register write maximum (tW, 9.6).
	uint32 sectorEraseMs = 0;           // 4 KB erase (0x20 and 0x21).
	uint32 block32EraseMs = 0;          // 32 KB erase (0x52).
	uint32 block64EraseMs = 0;          // 64 KB erase (0xD8 and 0xDC).
	uint32 chipEraseMs = 0;             // Chip erase of the active die (0xC7, 0x60).


	// The typical erase times of the W25Q128JV AC table (tSE, tBE1, tBE2, tCE).
	static SimNorTiming Typical() {
		SimNorTiming timing;
		timing.writeStatusMs = 10;
		timing.sectorEraseMs = 45;
		timing.block32EraseMs = 120;
		timing.block64EraseMs = 150;
		timing.chipEraseMs = 40000;
		return timing;
	}


	// The maximum erase times of the W25Q128JV AC table.
	static SimNorTiming Maximum() {
		SimNorTiming timing;
		timing.writeStatusMs = 15;
		timing.sectorEraseMs = 400;
		timing.block32EraseMs = 1600;
		timing.block64EraseMs = 2000;
		timing.chipEraseMs = 200000;
		return timing;
	}
};


// What a fixture is: the capacity, the number of dies, the JEDEC ID bytes (9Fh), the device ID (ABh), the timing, and the SFDP space
// (5Ah) from address 0. An empty sfdp is a part with no SFDP: every byte reads FFh.
struct SimNorFixture {
	uint32 capacity = 0;
	uint32 dieCount = 1;
	uint8 protection = 0;               // The block protect bits of status register 1: SEC (bit 6), TB (bit 5), BP2 to BP0 (bits 4 to 2).
	uint8 status2 = 0;                  // Status register 2: CMP is bit 6.
	std::array<uint8, 3> jedecId{};
	uint8 deviceId = 0;
	SimNorTiming timing{};
	std::vector<uint8> sfdp;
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
	uint32 dieSelects = 0;
	uint32 dieSelectOnSingleDie = 0;
	uint32 badDieId = 0;
	uint32 accessWithoutDieSelect = 0;
	uint32 protectedWrite = 0;
	uint32 writeStatusWrites = 0;
	uint32 beginWriteBytes = 0;
	uint32 waitWriteBytes = 0;
	uint32 sfdpReads = 0;
	uint32 ignoredPowerCut = 0;
};


class SimSpiNor {
private:
	enum class Kind : uint8 {
		None,
		Status,
		Status2,
		WriteStatus1,
		JedecId,
		ReleaseId,
		DieSelect,
		Read,
		Program,
		SectorErase,
		Block32Erase,
		Block64Erase,
		ChipErase,
		Sfdp
	};

	static constexpr uint32 sixteenMb = 16u * 1024u * 1024u;
	static constexpr uint32 pageBytes = 256;

	SimNorFixture fixture;
	std::vector<uint8> array;
	SimNorCounters counters;
	uint8 protection = 0;

	bool windowOpen = false;
	bool opcodeSeen = false;
	bool refused = false;
	bool dieBreach = false;
	bool wel = false;
	bool powerDown = false;
	bool resetArmed = false;
	bool dieSelectedSinceAccess = false;
	uint32 activeDie = 0;
	uint64 busyUntilMs = 0;

	Kind kind = Kind::None;
	uint8 opcode = 0;
	uint32 addressValue = 0;
	uint32 addressBytesLeft = 0;
	uint32 commandAddressBytes = 0;
	uint32 dummyBytesLeft = 0;
	uint32 effectiveAddress = 0;
	uint32 dieBase = 0;
	uint32 readColumn = 0;
	uint32 programColumn = 0;
	uint32 programBase = 0;
	uint32 programmedBytes = 0;
	uint32 idIndex = 0;
	uint32 statusBytes = 0;
	uint32 clockHz = 0;
	std::vector<uint32> windowClocks;
	std::vector<uint32> setClocks;
	bool powerLost = false;
	bool powerCutArmed = false;
	bool partialCut = false;
	uint32 writesBeforeCut = 0;
	uint32 cutProgramBytes = 0;
	uint32 writeCommandIndex = 0;
	uint32 partialLimit = 0;


public:
	explicit SimSpiNor(SimNorFixture chip) : fixture(chip), array(chip.capacity, static_cast<uint8>(0xFF)), protection(chip.protection) {
	}


	// The bus clock of the following windows. The bus sets it between windows, and the model returns the clock it set.
	Result<uint32> SetClock(uint32 hz) {
		setClocks.push_back(hz);
		clockHz = hz;
		return Ok<uint32>(clockHz);
	}


	uint32 ClockHz() const {
		return clockHz;
	}


	// The clock of each window the model opened, in order. A test checks the clock of every transaction with it.
	const std::vector<uint32>& WindowClocks() const {
		return windowClocks;
	}


	// Every SetClock request, in order.
	const std::vector<uint32>& SetClocks() const {
		return setClocks;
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
		return dieBreach ? ResultStatus::invalidParameter : ResultStatus::ok;
	}


	template<typename DataType>
	ResultStatus ReadArray(DataType* buffer, uint32 size) {
		for (uint32 index = 0; index < size; index++) {
			buffer[index] = static_cast<DataType>(ReadByte());
		}
		return dieBreach ? ResultStatus::invalidParameter : ResultStatus::ok;
	}


	// The adapter's asynchronous write, which a port without it answers with notSupported. The plain bus never calls it, so the
	// model refuses each call and counts it, and a test can assert that none was made.
	ResultStatus BeginWriteBytes(const uint8*, uint32) {
		counters.beginWriteBytes++;
		return ResultStatus::notSupported;
	}


	ResultStatus WaitWriteBytes(uint32) {
		counters.waitWriteBytes++;
		return ResultStatus::notSupported;
	}


	// The model's state, for the tests.
	const SimNorCounters& Counters() const {
		return counters;
	}


	std::span<const uint8> Array() const {
		return std::span<const uint8>(array.data(), array.size());
	}


	uint32 ActiveDie() const {
		return activeDie;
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


	// Arms a power cut. The write command with index afterWrites (the first write command is 0) is the one the cut stops: with
	// programBytes 0 the command is not carried out at all, and a program with programBytes above 0 takes that many data bytes and
	// then the power is lost. A write command that is not a program is refused when programBytes is above 0. Once the power is lost,
	// every command and data byte is ignored and counted in ignoredPowerCut, until RestorePower.
	void ArmPowerCut(uint32 afterWrites, uint32 programBytes) {
		powerCutArmed = true;
		writesBeforeCut = afterWrites;
		cutProgramBytes = programBytes;
		writeCommandIndex = 0;
	}


	// Restores the power after a cut: the chip is idle, write enable is off, and the array keeps what was programmed.
	void RestorePower() {
		powerLost = false;
		powerCutArmed = false;
		partialCut = false;
		wel = false;
		powerDown = false;
		resetArmed = false;
		activeDie = 0;
		dieSelectedSinceAccess = false;
		busyUntilMs = 0;
	}


	bool PowerLost() const {
		return powerLost;
	}


private:
	uint32 DieBytes() const {
		uint32 dies = fixture.dieCount == 0 ? 1 : fixture.dieCount;
		return fixture.capacity / dies;
	}


	uint8 Status1() const {
		uint8 status = 0;
		if (IsBusy()) {
			status = static_cast<uint8>(status | 0x01);
		}
		if (wel) {
			status = static_cast<uint8>(status | 0x02);
		}
		return static_cast<uint8>(status | (protection & 0x7C));
	}


	// The protected region of the block protect bits, in the table of the datasheet (7.1.15, CMP = 0, read). SEC = 0 protects 256 KB
	// doubling per BP step from 1 to 6, and all of the array at 7. SEC = 1 protects 4 KB doubling per step from 1 to 4 (the sector
	// rows), and the codes 5 to 7 are not in the table, so they protect the whole array here. TB = 1 is the lower end.
	bool ProtectedRegion(uint64& start, uint64& end) const {
		uint8 bp = static_cast<uint8>((protection >> 2) & 0x07);
		bool sector = ((protection >> 6) & 0x01) != 0;
		bool lower = ((protection >> 5) & 0x01) != 0;
		uint64 capacity = fixture.capacity;

		if (bp == 0) {
			return false;
		}

		uint64 size = capacity;
		if (sector && bp <= 4) {
			size = static_cast<uint64>(4096) << (bp - 1);
		} else if (!sector && bp <= 6) {
			size = static_cast<uint64>(256 * 1024) << (bp - 1);
		}

		if (size > capacity) {
			size = capacity;
		}

		start = lower ? 0 : capacity - size;
		end = start + size;
		return true;
	}


	bool Protected(uint64 from, uint64 length) const {
		uint64 start = 0;
		uint64 end = 0;
		if (!ProtectedRegion(start, end)) {
			return false;
		}
		return from < end && start < from + length;
	}


	void StartWindow() {
		windowOpen = true;
		windowClocks.push_back(clockHz);
		opcodeSeen = false;
		refused = false;
		dieBreach = false;
		kind = Kind::None;
		opcode = 0;
		addressValue = 0;
		addressBytesLeft = 0;
		commandAddressBytes = 0;
		dummyBytesLeft = 0;
		effectiveAddress = 0;
		dieBase = 0;
		readColumn = 0;
		programColumn = 0;
		programBase = 0;
		programmedBytes = 0;
		idIndex = 0;
		statusBytes = 0;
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

		if (powerLost) {
			counters.ignoredPowerCut++;
			refused = true;
			return;
		}

		if (powerDown && value != 0xAB) {
			counters.ignoredPowerDown++;
			refused = true;
			return;
		}

		if (IsBusy() && value != 0x05 && value != 0xC2) {
			counters.ignoredWhileBusy++;
			refused = true;
			return;
		}

		if (IsWriteOpcode(value)) {
			if (powerCutArmed && writeCommandIndex == writesBeforeCut) {
				powerCutArmed = false;
				bool programCommand = value == 0x02 || value == 0x12;
				if (!programCommand || cutProgramBytes == 0) {
					powerLost = true;
					counters.ignoredPowerCut++;
					refused = true;
					return;
				}
				partialCut = true;
				partialLimit = cutProgramBytes;
			}
			writeCommandIndex++;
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

			case 0x35:
				kind = Kind::Status2;
				break;

			case 0x01:
				kind = Kind::WriteStatus1;
				if (!wel) {
					counters.writeWithoutWel++;
					refused = true;
				}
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

			case 0xC2:
				kind = Kind::DieSelect;
				addressBytesLeft = 1;
				counters.dieSelects++;
				if (fixture.dieCount == 1) {
					counters.dieSelectOnSingleDie++;
				}
				break;

			case 0x66:
				resetArmed = true;
				break;

			case 0x99:
				if (resetArmed) {
					resetArmed = false;
					wel = false;
					activeDie = 0;
					dieSelectedSinceAccess = false;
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

			case 0x5A:
				StartSfdp();
				break;

			case 0x03:
				StartAddressed(Kind::Read, 0, 3);
				break;

			case 0x0B:
				StartAddressed(Kind::Read, 1, 3);
				break;

			case 0x13:
				StartAddressed(Kind::Read, 0, 4);
				break;

			case 0x0C:
				StartAddressed(Kind::Read, 1, 4);
				break;

			case 0x02:
				StartAddressed(Kind::Program, 0, 3);
				break;

			case 0x12:
				StartAddressed(Kind::Program, 0, 4);
				break;

			case 0x20:
				StartAddressed(Kind::SectorErase, 0, 3);
				break;

			case 0x21:
				StartAddressed(Kind::SectorErase, 0, 4);
				break;

			case 0x52:
				StartAddressed(Kind::Block32Erase, 0, 3);
				break;

			case 0xD8:
				StartAddressed(Kind::Block64Erase, 0, 3);
				break;

			case 0xDC:
				StartAddressed(Kind::Block64Erase, 0, 4);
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


	// A breach of the die rule: an access that no C2h preceded on a stacked part. Every access clears the mark. The breach is
	// counted and refused with invalidParameter, and the access has no effect.
	void NoteAccess() {
		bool breach = fixture.dieCount > 1 && !dieSelectedSinceAccess;
		dieSelectedSinceAccess = false;

		if (breach) {
			counters.accessWithoutDieSelect++;
			dieBreach = true;
			refused = true;
		}
	}


	// A command with an address of addressBytes bytes, and optionally dummy bytes (fast read). A write command needs write enable.
	void StartAddressed(Kind commandKind, uint32 dummyBytes, uint32 addressBytes) {
		kind = commandKind;
		addressBytesLeft = addressBytes;
		commandAddressBytes = addressBytes;
		dummyBytesLeft = dummyBytes;
		NoteAccess();

		if (IsWriteKind(commandKind) && !wel) {
			counters.writeWithoutWel++;
			refused = true;
		}

		if (addressBytes == 3 && fixture.capacity > sixteenMb) {
			counters.threeByteAboveSixteenMb++;
		}
	}


	void StartWriteWithoutAddress(Kind commandKind) {
		kind = commandKind;
		NoteAccess();

		if (!wel) {
			counters.writeWithoutWel++;
			refused = true;
			return;
		}

		uint64 start = 0;
		uint64 end = 0;
		if (ProtectedRegion(start, end)) {
			counters.protectedWrite++;
			refused = true;
		}
	}


	// RSFDP (5Ah): a 3-byte address, then one dummy byte (eight clocks, sent as FFh by the bus). The SFDP space is not a die, so the
	// command takes no C2h and is not an access of the die rule.
	void StartSfdp() {
		kind = Kind::Sfdp;
		addressBytesLeft = 3;
		commandAddressBytes = 3;
		dummyBytesLeft = 1;
	}


	static bool IsWriteKind(Kind commandKind) {
		return commandKind == Kind::Program || commandKind == Kind::SectorErase || commandKind == Kind::Block32Erase ||
			commandKind == Kind::Block64Erase || commandKind == Kind::ChipErase;
	}


	// A byte the driver writes after the opcode: the address, the dummy clock, then the data of a program.
	void WriteByte(uint8 value) {
		if (!windowOpen || powerLost) {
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

		if (kind == Kind::WriteStatus1) {
			if (statusBytes == 0) {
				protection = value;
				counters.writeStatusWrites++;
				wel = false;
				StartBusy(fixture.timing.writeStatusMs);
			}
			statusBytes++;
			return;
		}

		if (kind == Kind::Program) {
			ProgramByte(value);
		}
	}


	// The address is complete. C2h selects the die. An access takes an address inside the active die: a 3-byte address reaches only
	// the first 16 MB of a part above that size, and an address past the die is refused and counted.
	void AddressComplete() {
		if (kind == Kind::Sfdp) {
			readColumn = addressValue;
			counters.sfdpReads++;
			return;
		}

		if (kind == Kind::DieSelect) {
			if (addressValue < fixture.dieCount) {
				activeDie = addressValue;
			} else {
				counters.badDieId++;
			}
			dieSelectedSinceAccess = true;
			return;
		}

		if (addressValue >= DieBytes()) {
			counters.addressBeyondCapacity++;
			refused = true;
			return;
		}

		dieBase = activeDie * DieBytes();
		effectiveAddress = dieBase + addressValue;

		if (IsWriteKind(kind)) {
			uint64 length = kind == Kind::Program ? 1 : EraseUnitBytes(kind);
			if (Protected(effectiveAddress, length)) {
				counters.protectedWrite++;
				refused = true;
				return;
			}
		}
		readColumn = effectiveAddress;
		programBase = effectiveAddress & ~(pageBytes - 1);
		programColumn = effectiveAddress & (pageBytes - 1);

		if (kind == Kind::Read) {
			counters.reads++;
		}
	}


	// Programming clears bits only: the byte is ANDed into the array, and the column wraps at the page end.
	void ProgramByte(uint8 value) {
		array[programBase + programColumn] = static_cast<uint8>(array[programBase + programColumn] & value);
		programColumn = (programColumn + 1) & (pageBytes - 1);
		programmedBytes++;

		if (partialCut && programmedBytes == partialLimit) {
			partialCut = false;
			powerLost = true;
		}
	}


	// The write commands: write status, program, the erases and the chip erases.
	static bool IsWriteOpcode(uint8 value) {
		return value == 0x01 || value == 0x02 || value == 0x12 || value == 0x20 || value == 0x21 || value == 0x52 || value == 0xD8 ||
			value == 0xDC || value == 0xC7 || value == 0x60;
	}


	uint8 ReadByte() {
		if (!windowOpen || !opcodeSeen || refused) {
			return 0xFF;
		}

		switch (kind) {
			case Kind::Status:
				return Status1();

			case Kind::Status2:
				return fixture.status2;

			case Kind::JedecId: {
				uint8 value = fixture.jedecId[idIndex % 3];
				idIndex++;
				return value;
			}

			case Kind::ReleaseId:
				return fixture.deviceId;

			case Kind::Sfdp: {
				if (addressBytesLeft > 0 || dummyBytesLeft > 0) {
					return 0xFF;
				}
				uint8 value = readColumn < fixture.sfdp.size() ? fixture.sfdp[readColumn] : static_cast<uint8>(0xFF);
				readColumn++;
				return value;
			}

			case Kind::Read: {
				if (addressBytesLeft > 0 || dummyBytesLeft > 0) {
					return 0xFF;
				}
				uint8 value = array[readColumn];
				readColumn = dieBase + ((readColumn - dieBase + 1) % DieBytes());
				return value;
			}

			default:
				return 0xFF;
		}
	}


	// The window is closed. A command that was accepted and has its whole address is carried out now, as the chip does at the
	// chip-select rise.
	void Finish() {
		if (powerLost) {
			return;
		}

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
			uint32 start = activeDie * DieBytes();
			for (uint32 index = 0; index < DieBytes(); index++) {
				array[start + index] = 0xFF;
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
