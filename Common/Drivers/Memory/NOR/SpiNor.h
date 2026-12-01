#pragma once
#include <VHAL.h>
#include <Drivers/Interface/FlashBus/IFlashBus.h>
#include <Drivers/Memory/NOR/SpiNorChip.h>
#include <Drivers/Memory/RawFlash/IRawFlash.h>
#include <Utilities/Time/Ticks.h>
#include <array>
#include <span>


// The address policy of 3-byte opcodes: parts up to 16 MiB. A part above that limit is refused by Init (notSupported).
struct Address3 {
	static constexpr uint8 addressBytes = 3;
	static constexpr uint64 capacityLimit = 16u * 1024u * 1024u;
};


// A serial NOR driver on the memory bus (IFlashBus). The part is named by Config::part (a SpiNorChip of IC/). Init reads the
// JEDEC ID and checks it against that part. Every command waits for the operation the driver started before it, up to the bound
// of that operation (Config::busyTimeoutMs, or the part's maximum when it is 0), so the part never receives a command it would
// ignore.
//
// Program and erase return once the part accepts the command; WaitReady ends the operation.
//
//   SpiNor<Address3>::Config config;
//   config.part = &SpiNorIC::W25Q128JV;
//   SpiNor<Address3> flash(bus, config);
template<class AddressPolicy>
class SpiNor : public IRawFlash {
public:
	struct Config {
		uint32 busyTimeoutMs = 0;      // 0: the part's maximum for each operation.
		uint8 chipIndex = 0;           // The chip select on the bus. Init refuses an index at or above ChipCount().
		const SpiNorChip* part = nullptr;
	};


private:
	static constexpr uint8 opcodeWriteEnable = 0x06;
	static constexpr uint8 opcodeReadStatus1 = 0x05;
	static constexpr uint8 opcodeReadId = 0x9F;
	static constexpr uint8 opcodeFastRead = 0x0B;
	static constexpr uint8 opcodePageProgram = 0x02;
	static constexpr uint8 opcodeSectorErase = 0x20;
	static constexpr uint8 opcodeChipErase = 0xC7;
	static constexpr uint8 opcodePowerDown = 0xB9;
	static constexpr uint8 opcodeReleasePowerDown = 0xAB;
	static constexpr uint8 opcodeEnableReset = 0x66;
	static constexpr uint8 opcodeReset = 0x99;
	static constexpr uint8 statusBusy = 0x01;
	static constexpr uint32 fastReadDummyClocks = 8;
	static constexpr uint32 releaseDelayUs = 30;
	static constexpr uint32 resetDelayUs = 30;

	IFlashBus& bus;
	Config config;
	RawFlashGeometry geometry;
	bool operationPending = false;
	uint32 pendingBoundMs = 0;


public:
	SpiNor(IFlashBus& memoryBus, Config settings) : bus(memoryBus), config(settings) {
	}


	// Checks the chip index and the part, reads the JEDEC ID, and sets the geometry. notExist when no part answers, notRecognized
	// when the ID is not the named part's, and notSupported when the part is above the address policy's limit.
	ResultStatus Init() {
		if (config.chipIndex >= bus.ChipCount() || config.part == nullptr) {
			return ResultStatus::invalidParameter;
		}

		if (config.part->capacity > AddressPolicy::capacityLimit) {
			return ResultStatus::notSupported;
		}

		std::array<uint8, 3> id{};
		ResultStatus status = ReadId(id);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (IsNoPart(id)) {
			return ResultStatus::notExist;
		}

		if (id != config.part->jedecId) {
			return ResultStatus::notRecognized;
		}

		geometry.capacity = config.part->capacity;
		geometry.addressUnit = 1;
		geometry.programSize = config.part->pageBytes;
		geometry.eraseSize = config.part->sectorBytes;
		geometry.dieCount = 1;
		return ResultStatus::ok;
	}


	RawFlashGeometry GetGeometry() const override {
		return geometry;
	}


	// The identity from 9Fh. notExist when no part answers, and notRecognized when the ID is not the named part's.
	ResultStatus Identify(RawFlashIdentity& identity) override {
		std::array<uint8, 3> id{};
		ResultStatus status = ReadId(id);
		if (status != ResultStatus::ok) {
			return status;
		}

		identity.manufacturer = id[0];
		identity.memoryType = id[1];
		identity.capacityCode = id[2];
		identity.sfdpPresent = false;

		if (IsNoPart(id)) {
			return ResultStatus::notExist;
		}

		if (config.part != nullptr && id == config.part->jedecId) {
			return ResultStatus::ok;
		}

		return ResultStatus::notRecognized;
	}


	ResultStatus Read(RawFlashAddress address, std::span<uint8> data) override {
		if (geometry.capacity == 0) {
			return ResultStatus::noInit;
		}

		ResultStatus status = CheckRange(geometry, address, data.size());
		if (status != ResultStatus::ok || data.empty()) {
			return status;
		}

		status = WaitForPending();
		if (status != ResultStatus::ok) {
			return status;
		}

		FlashTransaction transaction = Transaction(opcodeFastRead, address);
		transaction.dummyCycles = static_cast<uint8>(fastReadDummyClocks);
		return bus.Read(transaction, data);
	}


	// Starts the page program of data at address. The range must lie inside one program unit (invalidParameter otherwise).
	ResultStatus Program(RawFlashAddress address, std::span<const uint8> data) override {
		if (geometry.capacity == 0) {
			return ResultStatus::noInit;
		}

		if (data.empty() || data.size() > geometry.programSize || (address.unit % geometry.programSize) + data.size() > geometry.programSize) {
			return ResultStatus::invalidParameter;
		}

		ResultStatus status = CheckRange(geometry, address, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		status = WaitForPending();
		if (status != ResultStatus::ok) {
			return status;
		}

		status = WriteEnable();
		if (status != ResultStatus::ok) {
			return status;
		}

		status = bus.Write(Transaction(opcodePageProgram, address), data);
		if (status != ResultStatus::ok) {
			return status;
		}

		BeginOperation(config.part->programMaxMs);
		return ResultStatus::ok;
	}


	// Starts the erase of the 4 KB unit at address. The address must be the first byte of the unit (invalidParameter otherwise).
	ResultStatus Erase(RawFlashAddress address) override {
		if (geometry.capacity == 0) {
			return ResultStatus::noInit;
		}

		ResultStatus status = CheckRange(geometry, address, geometry.eraseSize);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (address.unit % geometry.eraseSize != 0) {
			return ResultStatus::invalidParameter;
		}

		status = WaitForPending();
		if (status != ResultStatus::ok) {
			return status;
		}

		status = WriteEnable();
		if (status != ResultStatus::ok) {
			return status;
		}

		status = bus.Command(Transaction(opcodeSectorErase, address));
		if (status != ResultStatus::ok) {
			return status;
		}

		BeginOperation(config.part->sectorEraseMaxMs);
		return ResultStatus::ok;
	}


	// Starts the chip erase. The caller ends it with WaitReady, which can take minutes on a large part.
	ResultStatus EraseAll() override {
		if (geometry.capacity == 0) {
			return ResultStatus::noInit;
		}

		ResultStatus status = WaitForPending();
		if (status != ResultStatus::ok) {
			return status;
		}

		status = WriteEnable();
		if (status != ResultStatus::ok) {
			return status;
		}

		FlashTransaction transaction;
		transaction.opcode = opcodeChipErase;
		status = bus.Command(transaction);
		if (status != ResultStatus::ok) {
			return status;
		}

		BeginOperation(config.part->chipEraseMaxMs);
		return ResultStatus::ok;
	}


	// True while an operation this driver started is still running (the status register's BUSY bit).
	bool IsBusy() override {
		if (!operationPending) {
			return false;
		}

		uint8 status = 0;
		if (ReadStatus1(status) != ResultStatus::ok) {
			return true;
		}

		if ((status & statusBusy) != 0) {
			return true;
		}

		operationPending = false;
		return false;
	}


	// Waits up to timeoutMs for the running operation. ok when none runs or it ends; timeout when it does not end in time. A timeout
	// of 0 only polls, and it returns at once when the part is busy, before any delay.
	ResultStatus WaitReady(uint32 timeoutMs) override {
		if (!operationPending) {
			return ResultStatus::ok;
		}

		uint64 startMs = System::GetMs();

		while (IsBusy()) {
			if (timeoutMs == 0 || Ticks::Exceeded(System::GetMs(), startMs, static_cast<uint64>(timeoutMs))) {
				return ResultStatus::timeout;
			}

			System::DelayMs(1);
		}

		return ResultStatus::ok;
	}


	// Power down (B9h). The part ignores everything but Wake until then.
	ResultStatus PowerDown() {
		return bus.Command(Transaction(opcodePowerDown, RawFlashAddress{}));
	}


	// Release from power down (ABh), then the release time.
	ResultStatus Wake() {
		ResultStatus status = bus.Command(Transaction(opcodeReleasePowerDown, RawFlashAddress{}));
		System::DelayUs(releaseDelayUs);
		return status;
	}


	// Enable reset (66h) and reset (99h), back to back, then the reset time.
	ResultStatus Reset() {
		ResultStatus status = bus.Command(Transaction(opcodeEnableReset, RawFlashAddress{}));
		if (status != ResultStatus::ok) {
			return status;
		}

		status = bus.Command(Transaction(opcodeReset, RawFlashAddress{}));
		System::DelayUs(resetDelayUs);
		return status;
	}


private:
	// The transaction of a command with the address policy's address bytes.
	static FlashTransaction Transaction(uint8 opcode, RawFlashAddress address) {
		FlashTransaction transaction;
		transaction.opcode = opcode;
		transaction.address = address.unit;
		transaction.addressBytes = AddressPolicy::addressBytes;
		return transaction;
	}


	static bool IsNoPart(const std::array<uint8, 3>& id) {
		return (id[0] == 0xFF && id[1] == 0xFF && id[2] == 0xFF) || (id[0] == 0x00 && id[1] == 0x00 && id[2] == 0x00);
	}


	ResultStatus ReadId(std::array<uint8, 3>& id) {
		FlashTransaction transaction;
		transaction.opcode = opcodeReadId;
		return bus.Read(transaction, std::span<uint8>(id));
	}


	ResultStatus ReadStatus1(uint8& status) {
		FlashTransaction transaction;
		transaction.opcode = opcodeReadStatus1;
		return bus.Read(transaction, std::span<uint8>(&status, 1));
	}


	ResultStatus WriteEnable() {
		FlashTransaction transaction;
		transaction.opcode = opcodeWriteEnable;
		return bus.Command(transaction);
	}


	// The operation of the next command waits for the running one, up to the bound the caller set, or the part's maximum.
	ResultStatus WaitForPending() {
		if (!operationPending) {
			return ResultStatus::ok;
		}

		uint32 bound = config.busyTimeoutMs != 0 ? config.busyTimeoutMs : pendingBoundMs;
		return WaitReady(bound);
	}


	void BeginOperation(uint32 maxMs) {
		operationPending = true;
		pendingBoundMs = maxMs;
	}
};
