#pragma once
#include <VHAL.h>
#include <Drivers/Bus/FlashBus/IFlashBus.h>
#include <Drivers/Memory/PSRAM/SpiPsramChip.h>
#include <Drivers/Memory/RandomAccess/IRandomAccessMemory.h>
#include <array>
#include <cstddef>
#include <span>


// What the part says about itself: the eight identification bytes of 9Fh, the known-good-die flag and the density code. Init fills
// the first three bytes, which are the manufacturer, the known-good-die code and the density; Identify reads all eight.
struct SpiPsramIdentity {
	std::array<uint8, 8> id{};
	bool knownGoodDie = false;
	uint8 densityCode = 0;
};


// A serial PSRAM driver on the memory bus (IFlashBus). The part is named by Config::part (a SpiPsramChip of IC/). Init resets the
// part, reads the three identification bytes its check needs and checks them against that part; Identify resets and reads all
// eight, for a report. The part has no erase, no write enable and no busy bit; a read or write returns when its bus transactions
// have completed.
//
// Every transfer is one chip-select window, and the driver splits each range at the 1 KiB page edge and at the window bound of
// Config::ceMaxUs and Config::clockHz, so no window crosses a page and no data window holds CE# low longer than tCEM. The data
// transfers run at Config::clockHz. On a bus that can limit its clock (IFlashBus::CanLimitClock), every transfer carries it as its
// clock limit (IFlashBus::maxClockHz), so a bus faster than the data clock runs them at the data clock, and the Read ID transfers
// carry min(Config::clockHz, the part's Read ID maximum). Init refuses a clock above the part's maximum clock.
//
// A bus that cannot limit its clock carries no limit, so Init also refuses a clock above the Read ID maximum (33 MHz). The bus clock
// is then the caller's statement: the bus must already run at Config::clockHz before Init.
//
// The driver cannot read the bus clock (IFlashBus has no clock query), so on a bus that can limit it a bus slower than
// Config::clockHz is not detected: the window bound is then computed for a clock the bus does not run at, and a CE# low window can
// exceed tCEM. The bus must be set to at least Config::clockHz before Init.
//
//   SpiPsram::Config config;
//   config.part = &SpiPsramIC::APS6404L;
//   config.clockHz = 133'000'000;
//   config.ceMaxUs = 8;
//   SpiPsram psram(bus, config);
class SpiPsram : public IRandomAccessMemory {
public:
	struct Config {
		const SpiPsramChip* part = nullptr;
		uint32 clockHz = 0;          // The data clock. The bus must run at it or faster, and it clamps the bus to it. Init refuses one above the
		                             // part's maximum.
		uint32 ceMaxUs = 3;          // The CE# low maximum (tCEM). 3 fits both grades and lets Init read its three ID bytes at 25 MHz;
		                             // 8 is the standard grade and lets Identify read the full eight-byte EID at 25 MHz.
		uint8 chipIndex = 0;         // The chip select on the bus. Init refuses an index at or above ChipCount().
		uint64 windowOverheadNs = 0; // The in-window time that is not a bit of the window, in nanoseconds: the chip-select steps and the
		                             // window tail of the bus. The bound takes it out of tCEM, so a window carries fewer bytes. Zero counts none.
	};


private:
	static constexpr uint8 opcodeRead = 0x0B;
	static constexpr uint8 opcodeWrite = 0x02;
	static constexpr uint8 opcodeReadId = 0x9F;
	static constexpr uint8 opcodeResetEnable = 0x66;
	static constexpr uint8 opcodeReset = 0x99;
	static constexpr uint32 readDummyClocks = 8;
	static constexpr uint32 readHeaderBytes = 5;      // Opcode, three address bytes and one dummy byte.
	static constexpr uint32 writeHeaderBytes = 4;     // Opcode and three address bytes.
	static constexpr uint32 idHeaderBytes = 4;        // Opcode and three address bytes.
	static constexpr uint32 addressBytes = 3;
	static constexpr uint32 initIdentityBytes = 3;    // Manufacturer, known-good-die code and the density byte.
	static constexpr uint32 identityBytes = 8;
	static constexpr uint32 holdNs = 23;              // tCSP 2.5 ns and tCHD 20 ns, rounded up.
	static constexpr uint32 maxCeMaxUs = 1'000'000;   // A CE# low longer than one second is not a SPI part.

	IFlashBus& bus;
	Config config;
	uint32 windowBytes = 0;          // Bytes on the wire in one data window, header included.
	uint32 capacity = 0;
	SpiPsramIdentity identity;


public:
	SpiPsram(IFlashBus& memoryBus, Config settings) : bus(memoryBus), config(settings) {
	}


	// Checks the configuration, waits the power-up time, resets the part, reads the three ID bytes its check needs and checks them
	// against the named part. Sets the capacity. invalidParameter for a missing part, a bad chip index, a zero or excessive clock
	// or CE# bound, a clock above the part's maximum, a clock above the Read ID maximum on a bus that cannot limit its clock, a
	// window that cannot carry one read byte, or a seven-byte
	// ID window that does not fit tCEM. notExist and notRecognized come from the ID.
	ResultStatus Init() {
		ResultStatus status = CheckConfig();
		if (status != ResultStatus::ok) {
			return status;
		}

		if (!ExactFits(idHeaderBytes + initIdentityBytes)) {
			return ResultStatus::invalidParameter;
		}

		System::DelayUs(config.part->powerUpUs);

		status = Reset();
		if (status != ResultStatus::ok) {
			return status;
		}

		status = ReadIdentity(identity, initIdentityBytes);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = Classify(identity, initIdentityBytes);
		if (status != ResultStatus::ok) {
			return status;
		}

		capacity = config.part->capacity;
		return ResultStatus::ok;
	}


	uint32 GetCapacity() const override {
		return capacity;
	}


	// The identity read by the last Init or Identify, for a report or a test. Init fills the first three bytes and Identify all
	// eight; a byte not read is 0.
	const SpiPsramIdentity& GetIdentity() const {
		return identity;
	}


	// Reads all eight identification bytes after a reset. notExist when no part answers (all FF or all 00), notRecognized when the
	// part answers but is not the named one. invalidParameter when the 12-byte ID window does not fit tCEM at the configured clock.
	ResultStatus Identify(SpiPsramIdentity& out) {
		ResultStatus status = CheckConfig();
		if (status != ResultStatus::ok) {
			return status;
		}

		if (!ExactFits(idHeaderBytes + identityBytes)) {
			return ResultStatus::invalidParameter;
		}

		status = Reset();
		if (status != ResultStatus::ok) {
			return status;
		}

		status = ReadIdentity(out, identityBytes);
		if (status != ResultStatus::ok) {
			return status;
		}

		return Classify(out, identityBytes);
	}


	// Reads data.size() bytes at address. The bus is read in windows that stay inside one page and inside the CE# bound.
	ResultStatus Read(uint32 address, std::span<uint8> data) override {
		if (capacity == 0) {
			return ResultStatus::noInit;
		}

		ResultStatus status = CheckRange(capacity, address, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		// The transaction is built once for the range: each window changes only its address.
		FlashTransaction transaction = Addressed(opcodeRead, address, readDummyClocks);
		uint32 position = address;
		while (!data.empty()) {
			std::size_t chunk = ChunkBytes(position, data.size(), readHeaderBytes);
			transaction.address = position;
			status = MaskedWindow([this, &transaction, &data, chunk]() -> ResultStatus { return bus.Read(transaction, data.first(chunk)); });
			if (status != ResultStatus::ok) {
				return status;
			}

			data = data.subspan(chunk);
			position += static_cast<uint32>(chunk);
		}

		return ResultStatus::ok;
	}


	// Writes data.size() bytes at address. The bus is written in windows that stay inside one page and inside the CE# bound.
	ResultStatus Write(uint32 address, std::span<const uint8> data) override {
		if (capacity == 0) {
			return ResultStatus::noInit;
		}

		ResultStatus status = CheckRange(capacity, address, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		// The transaction is built once for the range: each window changes only its address.
		FlashTransaction transaction = Addressed(opcodeWrite, address, 0);
		uint32 position = address;
		while (!data.empty()) {
			std::size_t chunk = ChunkBytes(position, data.size(), writeHeaderBytes);
			transaction.address = position;
			status = MaskedWindow([this, &transaction, &data, chunk]() -> ResultStatus { return bus.Write(transaction, data.first(chunk)); });
			if (status != ResultStatus::ok) {
				return status;
			}

			data = data.subspan(chunk);
			position += static_cast<uint32>(chunk);
		}

		return ResultStatus::ok;
	}


	// Reset Enable (66h) and Reset (99h), then the reset time. The part returns to SPI mode and linear burst.
	ResultStatus Reset() {
		if (config.part == nullptr || config.chipIndex >= bus.ChipCount() || config.clockHz == 0 ||
			config.clockHz > config.part->maxClockHz) {
			return ResultStatus::invalidParameter;
		}

		ResultStatus status = MaskedWindow([this]() -> ResultStatus { return bus.Command(Opcode(opcodeResetEnable)); });
		if (status != ResultStatus::ok) {
			return status;
		}

		status = MaskedWindow([this]() -> ResultStatus { return bus.Command(Opcode(opcodeReset)); });
		System::DelayUs(config.part->resetUs);
		return status;
	}


private:
	// Runs one chip-select window with interrupts masked. tCEM is a maximum, and an interrupt inside a window would stretch CE# low. The
	// window bound (windowBytes) is the time of its bytes back to back, so the mask lasts at most ceMaxUs as long as the bytes go back to
	// back to back. Sections nest, so a window inside a caller's section is fine.
	template<typename Window>
	ResultStatus MaskedWindow(Window window) {
		System::CriticalSection(true);
		ResultStatus status = window();
		System::CriticalSection(false);
		return status;
	}


	// The configuration check and the window bound. Every refusal is invalidParameter.
	ResultStatus CheckConfig() {
		if (config.part == nullptr || config.chipIndex >= bus.ChipCount()) {
			return ResultStatus::invalidParameter;
		}

		if (config.part->capacity == 0 || config.part->pageBytes == 0) {
			return ResultStatus::invalidParameter;
		}

		// The page split uses a mask, so the page size must be a power of two.
		if ((config.part->pageBytes & (config.part->pageBytes - 1)) != 0) {
			return ResultStatus::invalidParameter;
		}

		if (config.clockHz == 0 || config.ceMaxUs == 0 || config.ceMaxUs > maxCeMaxUs) {
			return ResultStatus::invalidParameter;
		}

		// The data clock is the part's fast-read maximum at most. The driver splits every window at the page edge (ChunkBytes), so no
		// burst crosses a page, and the 84 MHz limit of a page crossing (AP 9.5 note, 16.6) never applies.
		if (config.clockHz > config.part->maxClockHz) {
			return ResultStatus::invalidParameter;
		}

		// A bus that cannot set its clock sends no limit, so the bus clock is the caller's clockHz. The Read ID maximum bounds it: the
		// ID transfer cannot be limited on such a bus.
		if (!bus.CanLimitClock() && config.clockHz > config.part->readIdMaxClockHz) {
			return ResultStatus::invalidParameter;
		}

		// The bit count of the window is microseconds times kilohertz divided by 1000; the byte budget is that divided by 8,
		// rounded down. The product must fit 32 bits, so a CE# bound that would overflow it is refused like the other invalid
		// parameters. The clock is truncated to whole kHz, which can only lower the budget, never raise it.
		uint32 clockKHz = config.clockHz / 1000u;
		if (clockKHz != 0 && config.ceMaxUs > 0xFFFFFFFFu / clockKHz) {
			return ResultStatus::invalidParameter;
		}

		uint32 raw = (config.ceMaxUs * clockKHz) / 8000u;
		if (raw <= readHeaderBytes + 1u) {
			return ResultStatus::invalidParameter;
		}
		windowBytes = raw - 1u;

		// The time the driver spends inside the window before and after the bytes (Config::windowOverheadNs) comes out of the bound as well:
		// the bytes of a window must fit tCEM less that time, at the bus clock. The smaller of the two bounds is the window.
		uint64 availableNs = static_cast<uint64>(config.ceMaxUs) * 1000u;
		if (availableNs <= config.windowOverheadNs) {
			return ResultStatus::invalidParameter;
		}
		uint64 timeBytes = (availableNs - config.windowOverheadNs) * config.clockHz / 8'000'000'000u;
		if (timeBytes < windowBytes) {
			windowBytes = static_cast<uint32>(timeBytes);
		}
		if (windowBytes <= readHeaderBytes) {
			return ResultStatus::invalidParameter;
		}
		return ResultStatus::ok;
	}


	// The exact tCEM bound of a Read ID window: its bytes plus tCSP and tCHD must fit the CE# low maximum. The Init read is seven
	// bytes (four command bytes and three data bytes) and the full Identify read is twelve; neither command can be split.
	bool ExactFits(uint32 bytes) const {
		uint64 availableNs = static_cast<uint64>(config.ceMaxUs) * 1000u;
		if (availableNs <= holdNs) {
			return false;
		}

		uint64 required = static_cast<uint64>(bytes) * 8u * 1'000'000'000u;
		return required <= (availableNs - holdNs) * IdClockHz();
	}


	// The clock of the Read ID transfers: the data clock, lowered to the Read ID maximum.
	uint32 IdClockHz() const {
		return config.clockHz < config.part->readIdMaxClockHz ? config.clockHz : config.part->readIdMaxClockHz;
	}


	// The clock limit to send with a transfer: the given clock on a bus that can limit its clock, and none (0) on a bus that cannot.
	uint32 Limit(uint32 hz) const {
		return bus.CanLimitClock() ? hz : 0;
	}


	// The bytes of a range that fit one page and one data window. The caller has checked the range and has data.
	std::size_t ChunkBytes(uint32 position, std::size_t remaining, uint32 headerBytes) const {
		uint32 pageOffset = position & (config.part->pageBytes - 1);
		std::size_t pageRoom = config.part->pageBytes - pageOffset;
		std::size_t windowRoom = windowBytes - headerBytes;
		std::size_t chunk = remaining < pageRoom ? remaining : pageRoom;
		return chunk < windowRoom ? chunk : windowRoom;
	}


	// A transaction with no address. Its clock limit is the data clock, so the bus never runs it above Config::clockHz.
	FlashTransaction Opcode(uint8 opcode) const {
		FlashTransaction transaction;
		transaction.opcode = opcode;
		transaction.chip = config.chipIndex;
		transaction.maxClockHz = Limit(config.clockHz);
		return transaction;
	}


	// A transaction with the part's three address bytes.
	FlashTransaction Addressed(uint8 opcode, uint32 address, uint32 dummyClocks) const {
		FlashTransaction transaction = Opcode(opcode);
		transaction.address = address;
		transaction.addressBytes = static_cast<uint8>(addressBytes);
		transaction.dummyCycles = static_cast<uint8>(dummyClocks);
		return transaction;
	}


	// Reads count identification bytes into the first count bytes of the identity; the rest is cleared.
	ResultStatus ReadIdentity(SpiPsramIdentity& out, uint32 count) {
		out.id = {};
		FlashTransaction transaction = Opcode(opcodeReadId);
		transaction.addressBytes = static_cast<uint8>(addressBytes);
		transaction.address = 0;
		transaction.maxClockHz = Limit(IdClockHz());
		std::array<uint8, identityBytes> id{};
		ResultStatus status = MaskedWindow([this, &transaction, &id, count]() -> ResultStatus { return bus.Read(transaction, std::span<uint8>(id.data(), count)); });
		if (status != ResultStatus::ok) {
			return status;
		}

		for (uint32 index = 0; index < count; index++) {
			out.id[index] = id[index];
		}

		return ResultStatus::ok;
	}


	// The identification is the named part's when the manufacturer and density match and the die passed. count is the number of
	// ID bytes that were read: three after Init, eight after Identify.
	ResultStatus Classify(SpiPsramIdentity& out, uint32 count) const {
		out.knownGoodDie = out.id[1] == config.part->kgdPass;
		out.densityCode = static_cast<uint8>(out.id[2] & config.part->densityMask);

		if (IsNoPart(out.id, count)) {
			return ResultStatus::notExist;
		}

		if (out.id[0] != config.part->manufacturer || !out.knownGoodDie || out.densityCode != config.part->densityCode) {
			return ResultStatus::notRecognized;
		}

		return ResultStatus::ok;
	}


	static bool IsNoPart(const std::array<uint8, 8>& id, uint32 count) {
		bool allFf = true;
		bool all00 = true;
		for (uint32 index = 0; index < count; index++) {
			allFf = allFf && id[index] == 0xFF;
			all00 = all00 && id[index] == 0x00;
		}

		return allFf || all00;
	}
};
