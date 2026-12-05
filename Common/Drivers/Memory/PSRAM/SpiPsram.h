#pragma once
#include <VHAL.h>
#include <Drivers/Interface/FlashBus/IFlashBus.h>
#include <Drivers/Memory/PSRAM/SpiPsramChip.h>
#include <Drivers/Memory/RandomAccess/IRandomAccessMemory.h>
#include <array>
#include <cstddef>
#include <span>


// What the part says about itself: the eight identification bytes of 9Fh, the known-good-die flag and the density code.
struct SpiPsramIdentity {
	std::array<uint8, 8> id{};
	bool knownGoodDie = false;
	uint8 densityCode = 0;
};


// A serial PSRAM driver on the memory bus (IFlashBus). The part is named by Config::part (a SpiPsramChip of IC/). Init resets the
// part, reads the identification and checks it against that part. The part has no erase, no write enable and no busy bit; a read
// or write returns when its bus transactions have completed.
//
// Every transfer is one chip-select window, and the driver splits each range at the 1 KiB page edge and at the window bound of
// Config::ceMaxUs and Config::clockHz, so no window crosses a page and no data window holds CE# low longer than tCEM. The bus clock
// is the clock of every transfer, because IFlashBus has no call that changes it; Init refuses a clock above the part's Read ID
// maximum.
//
//   SpiPsram::Config config;
//   config.part = &SpiPsramIC::APS6404L;
//   config.clockHz = 25'000'000;
//   config.ceMaxUs = 8;
//   SpiPsram psram(bus, config);
class SpiPsram : public IRandomAccessMemory {
public:
	struct Config {
		const SpiPsramChip* part = nullptr;
		uint32 clockHz = 0;          // The clock of every transfer. Init refuses one above the Read ID maximum.
		uint32 ceMaxUs = 3;          // The CE# low maximum (tCEM). 3 fits both grades; a standard-grade part may use 8.
		uint8 chipIndex = 0;         // The chip select on the bus. Init refuses an index at or above ChipCount().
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
	static constexpr uint32 identityBytes = 8;
	static constexpr uint32 holdNs = 23;              // tCSP 2.5 ns and tCHD 20 ns, rounded up.
	static constexpr uint32 maxCeMaxUs = 1'000'000;   // A CE# low longer than one second is not a SPI part.

	IFlashBus& bus;
	Config config;
	uint32 windowBytes = 0;          // Bytes on the wire in one data window, header included.
	uint64 capacity = 0;
	SpiPsramIdentity identity;


public:
	SpiPsram(IFlashBus& memoryBus, Config settings) : bus(memoryBus), config(settings) {
	}


	// Checks the configuration, waits the power-up time, resets the part, reads its ID and checks it against the named part. Sets
	// the capacity. invalidParameter for a missing part, a bad chip index, a zero or excessive clock or CE# bound, a clock above a
	// limit of the commands Init sends, or a window that cannot carry one read byte. notExist and notRecognized come from the ID.
	ResultStatus Init() {
		ResultStatus status = CheckConfig();
		if (status != ResultStatus::ok) {
			return status;
		}

		System::DelayUs(config.part->powerUpUs);

		status = Reset();
		if (status != ResultStatus::ok) {
			return status;
		}

		status = ReadIdentity(identity);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = Classify(identity);
		if (status != ResultStatus::ok) {
			return status;
		}

		capacity = config.part->capacity;
		return ResultStatus::ok;
	}


	uint64 GetCapacity() const override {
		return capacity;
	}


	// The identity read by the last Init or Identify, for a report or a test.
	const SpiPsramIdentity& GetIdentity() const {
		return identity;
	}


	// Reads the identification after a reset. notExist when no part answers (all FF or all 00), notRecognized when the part
	// answers but is not the named one.
	ResultStatus Identify(SpiPsramIdentity& out) {
		ResultStatus status = CheckConfig();
		if (status != ResultStatus::ok) {
			return status;
		}

		status = Reset();
		if (status != ResultStatus::ok) {
			return status;
		}

		status = ReadIdentity(out);
		if (status != ResultStatus::ok) {
			return status;
		}

		return Classify(out);
	}


	// Reads data.size() bytes at address. The bus is read in windows that stay inside one page and inside the CE# bound.
	ResultStatus Read(uint64 address, std::span<uint8> data) override {
		if (capacity == 0) {
			return ResultStatus::noInit;
		}

		ResultStatus status = CheckRange(capacity, address, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		uint64 position = address;
		while (!data.empty()) {
			std::size_t chunk = ChunkBytes(position, data.size(), readHeaderBytes);
			status = bus.Read(Addressed(opcodeRead, position, readDummyClocks), data.first(chunk));
			if (status != ResultStatus::ok) {
				return status;
			}

			data = data.subspan(chunk);
			position += chunk;
		}

		return ResultStatus::ok;
	}


	// Writes data.size() bytes at address. The bus is written in windows that stay inside one page and inside the CE# bound.
	ResultStatus Write(uint64 address, std::span<const uint8> data) override {
		if (capacity == 0) {
			return ResultStatus::noInit;
		}

		ResultStatus status = CheckRange(capacity, address, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		uint64 position = address;
		while (!data.empty()) {
			std::size_t chunk = ChunkBytes(position, data.size(), writeHeaderBytes);
			status = bus.Write(Addressed(opcodeWrite, position, 0), data.first(chunk));
			if (status != ResultStatus::ok) {
				return status;
			}

			data = data.subspan(chunk);
			position += chunk;
		}

		return ResultStatus::ok;
	}


	// Reset Enable (66h) and Reset (99h), then the reset time. The part returns to SPI mode and linear burst.
	ResultStatus Reset() {
		if (config.part == nullptr || config.chipIndex >= bus.ChipCount() || config.clockHz == 0 ||
			config.clockHz > config.part->maxClockHz) {
			return ResultStatus::invalidParameter;
		}

		ResultStatus status = bus.Command(Opcode(opcodeResetEnable));
		if (status != ResultStatus::ok) {
			return status;
		}

		status = bus.Command(Opcode(opcodeReset));
		System::DelayUs(config.part->resetUs);
		return status;
	}


private:
	// The configuration check and the window bound. Every refusal is invalidParameter.
	ResultStatus CheckConfig() {
		if (config.part == nullptr || config.chipIndex >= bus.ChipCount()) {
			return ResultStatus::invalidParameter;
		}

		if (config.part->capacity == 0 || config.part->pageBytes == 0) {
			return ResultStatus::invalidParameter;
		}

		if (config.clockHz == 0 || config.ceMaxUs == 0 || config.ceMaxUs > maxCeMaxUs) {
			return ResultStatus::invalidParameter;
		}

		if (config.clockHz > config.part->readIdMaxClockHz || config.clockHz > config.part->maxClockHz) {
			return ResultStatus::invalidParameter;
		}

		uint64 raw = static_cast<uint64>(config.ceMaxUs) * config.clockHz / 8'000'000u;
		if (raw <= static_cast<uint64>(readHeaderBytes) + 1u) {
			return ResultStatus::invalidParameter;
		}
		windowBytes = static_cast<uint32>(raw - 1u);

		// The Read ID command cannot be split: its 96 clocks plus tCSP and tCHD must fit the CE# low maximum exactly.
		uint64 availableNs = static_cast<uint64>(config.ceMaxUs) * 1000u;
		if (availableNs <= holdNs) {
			return ResultStatus::invalidParameter;
		}
		uint64 required = static_cast<uint64>(idHeaderBytes + identityBytes) * 8u * 1'000'000'000u;
		if (required > (availableNs - holdNs) * config.clockHz) {
			return ResultStatus::invalidParameter;
		}

		return ResultStatus::ok;
	}


	// The bytes of a range that fit one page and one data window. The caller has checked the range and has data.
	std::size_t ChunkBytes(uint64 position, std::size_t remaining, uint32 headerBytes) const {
		uint32 pageOffset = static_cast<uint32>(position % config.part->pageBytes);
		std::size_t pageRoom = config.part->pageBytes - pageOffset;
		std::size_t windowRoom = windowBytes - headerBytes;
		std::size_t chunk = remaining < pageRoom ? remaining : pageRoom;
		return chunk < windowRoom ? chunk : windowRoom;
	}


	// A transaction with no address.
	FlashTransaction Opcode(uint8 opcode) const {
		FlashTransaction transaction;
		transaction.opcode = opcode;
		transaction.chip = config.chipIndex;
		return transaction;
	}


	// A transaction with the part's three address bytes.
	FlashTransaction Addressed(uint8 opcode, uint64 address, uint32 dummyClocks) const {
		FlashTransaction transaction = Opcode(opcode);
		transaction.address = static_cast<uint32>(address);
		transaction.addressBytes = static_cast<uint8>(addressBytes);
		transaction.dummyCycles = static_cast<uint8>(dummyClocks);
		return transaction;
	}


	ResultStatus ReadIdentity(SpiPsramIdentity& out) {
		FlashTransaction transaction = Opcode(opcodeReadId);
		transaction.addressBytes = static_cast<uint8>(addressBytes);
		transaction.address = 0;
		std::array<uint8, identityBytes> id{};
		ResultStatus status = bus.Read(transaction, std::span<uint8>(id));
		if (status != ResultStatus::ok) {
			return status;
		}

		out.id = id;
		return ResultStatus::ok;
	}


	// The identification is the named part's when the manufacturer and density match and the die passed.
	ResultStatus Classify(SpiPsramIdentity& out) const {
		out.knownGoodDie = out.id[1] == config.part->kgdPass;
		out.densityCode = static_cast<uint8>(out.id[2] & config.part->densityMask);

		if (IsNoPart(out.id)) {
			return ResultStatus::notExist;
		}

		if (out.id[0] != config.part->manufacturer || !out.knownGoodDie || out.densityCode != config.part->densityCode) {
			return ResultStatus::notRecognized;
		}

		return ResultStatus::ok;
	}


	static bool IsNoPart(const std::array<uint8, 8>& id) {
		bool allFf = true;
		bool all00 = true;
		for (std::size_t index = 0; index < id.size(); index++) {
			allFf = allFf && id[index] == 0xFF;
			all00 = all00 && id[index] == 0x00;
		}

		return allFf || all00;
	}
};
