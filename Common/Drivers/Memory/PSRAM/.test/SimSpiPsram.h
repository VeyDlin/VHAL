#pragma once
#include <VHAL.h>
#include <Utilities/Result/Result.h>
#include <array>
#include <cstddef>
#include <span>
#include <vector>


// A fixture of the modelled part: its geometry, the bus clock, the CE# low maximum and its identification bytes. The defaults are
// the board part: 8 MiB, 1 KiB pages, the 0D 5D 52 ID on a 25 MHz bus with an 8 us CE# bound.
struct SimPsramFixture {
	uint32 capacity = 8u * 1024u * 1024u;
	uint32 pageBytes = 1024;
	uint32 clockHz = 25'000'000;
	uint32 ceMaxUs = 8;
	uint32 readIdMaxHz = 33'000'000;
	uint32 slowReadMaxHz = 33'000'000;
	uint32 maxClockHz = 133'000'000;
	uint32 powerUpUs = 150;
	std::array<uint8, 8> id{ 0x0D, 0x5D, 0x52, 0xD2, 0x70, 0x0B, 0xB9, 0xBB };
};


// The counts of the breaches and of the accepted commands.
struct SimPsramCounters {
	uint32 commands = 0;
	uint32 windows = 0;
	uint32 reads = 0;
	uint32 writes = 0;
	uint32 idReads = 0;
	uint32 resets = 0;
	uint32 resetCancels = 0;
	uint32 resetWithoutEnable = 0;
	uint32 unknownCommands = 0;
	uint32 quadCommands = 0;
	uint32 wrapToggles = 0;
	uint32 slowReads = 0;
	uint32 slowReadAboveLimit = 0;
	uint32 idWithoutReset = 0;
	uint32 idAboveLimit = 0;
	uint32 clockChangeInWindow = 0;
	uint32 ceLowTooLong = 0;
	uint32 pageCrossings = 0;
	uint32 pageCrossAbove84 = 0;
	uint32 addressBeyondCapacity = 0;
	uint32 incompleteCommand = 0;
	uint32 commandBeforePowerUp = 0;
	uint32 maxBytesInWindow = 0;
	uint32 bytesInLastWindow = 0;
};


// A host model of a serial PSRAM chip, on the window interface of the SPI fake: Continuous(true) opens a chip-select window,
// WriteArray and ReadArray move bytes, and Continuous(false) closes it. The model parses the bytes as the chip does and enforces
// the part's rules; a breach is counted and has no effect on the array, so a test asserts that the driver caused none.
//
// Rules: a window holds at most the tCEM bound of the fixture's ceMaxUs and clock, except that the 12-byte Read ID window is
// accepted when its exact tCEM bound fits. A burst is linear (crosses a page) or wrap 32 after C0h; a crossing above 84 MHz is a
// breach. 66h arms the reset and 99h completes it; any other command between them cancels it. 9Fh requires a completed reset and a
// clock at or below 33 MHz. The array is kept across a reset (the datasheet does not say a reset clears it).
class SimSpiPsram {
private:
	enum class Kind : uint8 {
		none,
		read,
		write,
		id
	};

	static constexpr uint32 identityBytes = 8;
	static constexpr uint32 holdNs = 23;              // tCSP 2.5 ns and tCHD 20 ns, rounded up.
	static constexpr uint32 pageCrossMaxHz = 84'000'000;
	static constexpr uint32 wrapBytes = 32;

	SimPsramFixture fixture;
	std::vector<uint8> array;
	SimPsramCounters counters;
	uint64 powerUpAtMs = 0;
	uint32 clockHz = 0;

	std::vector<uint32> windowClocks;
	std::vector<uint32> setClocks;

	bool windowOpen = false;
	bool opcodeSeen = false;
	bool refused = false;
	bool resetArmed = false;
	bool resetDone = false;
	bool wrap32 = false;

	Kind kind = Kind::none;
	uint8 opcode = 0;
	uint32 addressValue = 0;
	uint32 addressBytesLeft = 0;
	uint32 dummyBytesLeft = 0;
	uint32 readColumn = 0;
	bool readStarted = false;
	uint32 writeStart = 0;
	uint32 idIndex = 0;
	uint32 bytesInWindow = 0;
	std::vector<uint8> writeData;


public:
	explicit SimSpiPsram(SimPsramFixture chip)
		: fixture(chip),
		  array(chip.capacity, static_cast<uint8>(0xFF)),
		  powerUpAtMs(System::GetMs()),
		  clockHz(chip.clockHz) {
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


	// The bus clock of the following windows. The bus sets it between windows; the model returns the clock it set, which is the
	// requested one. A change inside an open window is counted (clockChangeInWindow) and still applied.
	Result<uint32> SetClock(uint32 hz) {
		if (windowOpen) {
			counters.clockChangeInWindow++;
		}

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


	// The model's state, for the tests.
	const SimPsramCounters& Counters() const {
		return counters;
	}


	std::span<const uint8> Array() const {
		return std::span<const uint8>(array.data(), array.size());
	}


	void ClearCounters() {
		counters = SimPsramCounters();
	}


private:
	void StartWindow() {
		windowOpen = true;
		windowClocks.push_back(clockHz);
		opcodeSeen = false;
		refused = false;
		kind = Kind::none;
		opcode = 0;
		addressValue = 0;
		addressBytesLeft = 0;
		dummyBytesLeft = 0;
		readColumn = 0;
		readStarted = false;
		writeStart = 0;
		idIndex = 0;
		bytesInWindow = 0;
		writeData.clear();
	}


	void EndWindow() {
		if (windowOpen && opcodeSeen) {
			uint32 allowed = CeWindowBytes();
			if (kind == Kind::id && ExactFits(bytesInWindow)) {
				allowed = bytesInWindow;
			}

			if (bytesInWindow > allowed) {
				counters.ceLowTooLong++;
				refused = true;
			}

			if (!refused && addressBytesLeft > 0) {
				counters.incompleteCommand++;
				refused = true;
			}

			if (!refused) {
				NoteWriteCrossing();
			}

			counters.bytesInLastWindow = bytesInWindow;
			if (bytesInWindow > counters.maxBytesInWindow) {
				counters.maxBytesInWindow = bytesInWindow;
			}

			if (!refused) {
				Finish();
			}

			counters.windows++;
		}

		windowOpen = false;
		opcodeSeen = false;
		kind = Kind::none;
		writeData.clear();
	}


	// The bytes on the wire that a data window may hold. The floor of tCEM at the clock, less one byte for tCSP and tCHD: one byte
	// is at least 60 ns at the part's 133 MHz maximum, which is more than the 23 ns of the two timings.
	uint32 CeWindowBytes() const {
		uint64 raw = static_cast<uint64>(fixture.ceMaxUs) * clockHz / 8'000'000u;
		if (raw == 0) {
			return 0;
		}
		return static_cast<uint32>(raw - 1u);
	}


	// The exact tCEM bound of a Read ID window: its bytes plus tCSP and tCHD must fit the CE# low maximum. The Init read is seven
	// bytes (four command bytes and three data bytes); the full Identify read is twelve.
	bool ExactFits(uint32 bytes) const {
		uint64 availableNs = static_cast<uint64>(fixture.ceMaxUs) * 1000u;
		if (availableNs <= holdNs) {
			return false;
		}

		uint64 required = static_cast<uint64>(bytes) * 8u * 1'000'000'000u;
		return required <= (availableNs - holdNs) * clockHz;
	}


	bool BeforePowerUp() const {
		uint64 elapsedUs = (System::GetMs() - powerUpAtMs) * 1000u;
		return elapsedUs < fixture.powerUpUs;
	}


	void StartCommand(uint8 value) {
		counters.commands++;
		opcodeSeen = true;
		opcode = value;

		if (BeforePowerUp()) {
			counters.commandBeforePowerUp++;
			refused = true;
			return;
		}

		if (resetArmed && value != 0x99) {
			resetArmed = false;
			counters.resetCancels++;
		}

		switch (value) {
			case 0x66:
				resetArmed = true;
				break;

			case 0x99:
				if (resetArmed) {
					resetArmed = false;
					resetDone = true;
					wrap32 = false;
					counters.resets++;
				} else {
					counters.resetWithoutEnable++;
					refused = true;
				}
				break;

			case 0x9F:
				StartAddressed(Kind::id, 0, 3);
				if (!resetDone) {
					counters.idWithoutReset++;
					refused = true;
				}
				if (clockHz > fixture.readIdMaxHz) {
					counters.idAboveLimit++;
					refused = true;
				}
				break;

			case 0x03:
				StartAddressed(Kind::read, 0, 3);
				counters.slowReads++;
				if (clockHz > fixture.slowReadMaxHz) {
					counters.slowReadAboveLimit++;
					refused = true;
				}
				break;

			case 0x0B:
				StartAddressed(Kind::read, 1, 3);
				break;

			case 0x02:
				StartAddressed(Kind::write, 0, 3);
				break;

			case 0xC0:
				wrap32 = !wrap32;
				counters.wrapToggles++;
				break;

			case 0x35:
			case 0x38:
			case 0xEB:
			case 0xF5:
				counters.quadCommands++;
				refused = true;
				break;

			default:
				counters.unknownCommands++;
				refused = true;
				break;
		}
	}


	void StartAddressed(Kind commandKind, uint32 dummyBytes, uint32 addressBytes) {
		kind = commandKind;
		addressBytesLeft = addressBytes;
		dummyBytesLeft = dummyBytes;
	}


	void WriteByte(uint8 value) {
		if (!windowOpen) {
			return;
		}

		bytesInWindow++;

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

		if (kind == Kind::write) {
			writeData.push_back(value);
		}
	}


	void AddressComplete() {
		if (addressValue >= fixture.capacity) {
			counters.addressBeyondCapacity++;
			refused = true;
			return;
		}

		readColumn = addressValue;
		readStarted = false;
		writeStart = addressValue;
		idIndex = 0;
		writeData.clear();

		if (kind == Kind::read) {
			counters.reads++;
		}
		if (kind == Kind::id) {
			counters.idReads++;
		}
	}


	uint8 ReadByte() {
		if (!windowOpen) {
			return 0xFF;
		}

		bytesInWindow++;

		if (!opcodeSeen || refused || addressBytesLeft > 0 || dummyBytesLeft > 0) {
			return 0xFF;
		}

		if (kind == Kind::read) {
			// A crossing is counted when the first byte of the new page is read, so a window that ends exactly at the page edge
			// has not crossed it.
			if (readStarted && readColumn % fixture.pageBytes == 0) {
				counters.pageCrossings++;
				if (clockHz > pageCrossMaxHz) {
					counters.pageCrossAbove84++;
					refused = true;
				}
			}

			readStarted = true;
			uint8 value = array[readColumn];
			readColumn = NextColumn(readColumn);
			return value;
		}

		if (kind == Kind::id) {
			uint8 value = idIndex < identityBytes ? fixture.id[idIndex] : 0xFF;
			idIndex++;
			return value;
		}

		return 0xFF;
	}


	// The next column of a linear or wrap-32 burst.
	uint32 NextColumn(uint32 column) const {
		if (wrap32) {
			uint32 base = column & ~(wrapBytes - 1u);
			return base + ((column + 1u) & (wrapBytes - 1u));
		}

		uint32 next = column + 1u;
		if (next >= fixture.capacity) {
			next = 0;
		}
		return next;
	}


	// The crossing of a write burst is known at the window's end, before any byte is committed, so a crossing above 84 MHz leaves
	// the array unchanged.
	void NoteWriteCrossing() {
		if (kind != Kind::write || writeData.empty() || wrap32) {
			return;
		}

		uint64 startOffset = writeStart % fixture.pageBytes;
		if (startOffset + writeData.size() <= fixture.pageBytes) {
			return;
		}

		counters.pageCrossings++;
		if (clockHz > pageCrossMaxHz) {
			counters.pageCrossAbove84++;
			refused = true;
		}
	}


	void Finish() {
		if (kind != Kind::write || writeData.empty()) {
			return;
		}

		uint32 column = writeStart;
		for (std::size_t index = 0; index < writeData.size(); index++) {
			array[column] = writeData[index];
			column = CommitNextColumn(column);
		}

		counters.writes++;
	}


	uint32 CommitNextColumn(uint32 column) const {
		if (wrap32) {
			uint32 base = column & ~(wrapBytes - 1u);
			return base + ((column + 1u) & (wrapBytes - 1u));
		}

		uint32 next = column + 1u;
		if (next >= fixture.capacity) {
			next = 0;
		}
		return next;
	}
};
