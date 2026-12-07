#pragma once
#include <VHAL.h>
#include <Drivers/Bus/FlashBus/IFlashBus.h>
#include <Drivers/Memory/NOR/SpiNorChip.h>
#include <Drivers/Memory/RawFlash/IRawFlash.h>
#include <Utilities/Time/Ticks.h>
#include <array>
#include <cstddef>
#include <span>


// The address policies of the driver. Address3 is the 3-byte opcode set, for parts up to 16 MiB. Address4 is the dedicated 4-byte
// opcode set, for parts above 16 MiB and up to 4 GiB; the driver never switches the address mode, so the 4-byte codes are the
// ones the part lists for the 4-byte address instructions (W25Q256JV 8.1.2 Table 1 and 8.1.4 Table 3, and W25M512JW Table 1).
// A policy names a part's class: Init refuses a part outside the policy's capacity range with notSupported.
struct Address3 {
	static constexpr uint8 addressBytes = 3;
	static constexpr uint64 capacityFloor = 0;
	static constexpr uint64 capacityLimit = 16u * 1024u * 1024u;
	static constexpr uint8 readOpcode = 0x03;
	static constexpr uint8 fastReadOpcode = 0x0B;
	static constexpr uint8 programOpcode = 0x02;
	static constexpr uint8 sectorEraseOpcode = 0x20;
	static constexpr uint8 block32EraseOpcode = 0x52;
	static constexpr uint8 block64EraseOpcode = 0xD8;
};


struct Address4 {
	static constexpr uint8 addressBytes = 4;
	static constexpr uint64 capacityFloor = 16u * 1024u * 1024u;
	static constexpr uint64 capacityLimit = 4ull * 1024u * 1024u * 1024u;
	static constexpr uint8 readOpcode = 0x13;
	static constexpr uint8 fastReadOpcode = 0x0C;
	static constexpr uint8 programOpcode = 0x12;
	static constexpr uint8 sectorEraseOpcode = 0x21;
	static constexpr uint8 block32EraseOpcode = 0x00;
	static constexpr uint8 block64EraseOpcode = 0xDC;
};


// A serial NOR driver on the memory bus (IFlashBus). The part is named by Config::part (a SpiNorChip of IC/). Init reads the
// JEDEC ID and checks it against that part. Every command waits for the operation the driver started before it, up to the bound
// of that operation (Config::busyTimeoutMs, or the part's maximum when it is 0), so the part never receives a command it would
// ignore.
//
// A stacked part (dieCount above 1) has equal dies. The driver sends C2h with the die index before each access to that die, and it
// keeps no die state, because the selected die after a reset is not known. A read that crosses a die edge is split. A single-die
// part gets no C2h.
//
// Program and erase return once the part accepts the command; WaitReady ends the operation.
//
//   SpiNor<Address3>::Config config;
//   config.part = &SpiNorIC::W25Q128JV;
//   SpiNor<Address3> flash(bus, config);
template<class AddressPolicy>
class SpiNor : public IRawFlash {
public:
	// Keeps the shared Read(uint32, span) visible next to the raw Read(RawFlashAddress, span) declared below.
	using IRawFlash::Read;

	struct Config {
		uint32 busyTimeoutMs = 0;      // 0: the part's maximum for each operation.
		uint8 chipIndex = 0;           // The chip select on the bus. Init refuses an index at or above ChipCount().
		const SpiNorChip* part = nullptr;
	};


private:
	static constexpr uint8 opcodeWriteEnable = 0x06;
	static constexpr uint8 opcodeReadStatus1 = 0x05;
	static constexpr uint8 opcodeReadStatus2 = 0x35;
	static constexpr uint8 opcodeWriteStatus1 = 0x01;
	static constexpr uint8 opcodeReadId = 0x9F;
	static constexpr uint8 opcodeSelectDie = 0xC2;
	static constexpr uint8 opcodeChipErase = 0xC7;
	static constexpr uint8 opcodePowerDown = 0xB9;
	static constexpr uint8 opcodeReleasePowerDown = 0xAB;
	static constexpr uint8 opcodeEnableReset = 0x66;
	static constexpr uint8 opcodeReset = 0x99;
	static constexpr uint8 statusBusy = 0x01;
	static constexpr uint32 fastReadDummyClocks = 8;
	static constexpr uint32 block32Bytes = 32u * 1024u;
	static constexpr uint32 block64Bytes = 64u * 1024u;
	static constexpr uint32 releaseDelayUs = 30;
	static constexpr uint32 resetDelayUs = 30;

	IFlashBus& bus;
	Config config;
	RawFlashGeometry geometry;
	bool operationPending = false;
	bool complementProtect = false;
	uint32 pendingBoundMs = 0;


public:
	SpiNor(IFlashBus& memoryBus, Config settings) : bus(memoryBus), config(settings) {
	}


	// Checks the chip index and the part, reads the JEDEC ID, and sets the geometry. notSupported when the part is outside the
	// policy's capacity range, notExist when no part answers, and notRecognized when the ID is not the named part's.
	ResultStatus Init() {
		if (config.chipIndex >= bus.ChipCount() || config.part == nullptr) {
			return ResultStatus::invalidParameter;
		}

		if (config.part->capacity > AddressPolicy::capacityLimit || config.part->capacity <= AddressPolicy::capacityFloor) {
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

		if (!IdMatches(*config.part, id)) {
			return ResultStatus::notRecognized;
		}

		uint8 status2 = 0;
		status = ReadStatus2(status2);
		if (status != ResultStatus::ok) {
			return status;
		}

		// CMP reverses the block protect table. The driver decodes the default table only, so a part with CMP set takes no writes.
		complementProtect = (status2 & 0x40) != 0;

		geometry.capacity = config.part->capacity;
		geometry.addressUnit = 1;
		geometry.programSize = config.part->pageBytes;
		geometry.eraseSize = config.part->sectorBytes;
		geometry.dieCount = config.part->dieCount;
		return ResultStatus::ok;
	}


	RawFlashGeometry GetGeometry() const override {
		return geometry;
	}


	// The identity from 9Fh. notExist when no part answers, and notRecognized when the ID is not the named part's.
	ResultStatus Identify(RawFlashIdentity& identity) override {
		ResultStatus status = WaitPartReady();
		if (status != ResultStatus::ok) {
			return status;
		}

		std::array<uint8, 3> id{};
		status = ReadId(id);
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

		if (config.part != nullptr && IdMatches(*config.part, id)) {
			identity.sfdpPresent = config.part->sfdp;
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

		status = WaitPartReady();
		if (status != ResultStatus::ok) {
			return status;
		}

		uint64 position = address.unit;
		uint64 dieBytes = DieBytes();
		while (!data.empty()) {
			uint64 die = position / dieBytes;
			uint64 local = position - die * dieBytes;
			uint64 room = dieBytes - local;
			std::size_t chunk = data.size() < room ? data.size() : static_cast<std::size_t>(room);

			status = SelectDie(die);
			if (status != ResultStatus::ok) {
				return status;
			}

			FlashTransaction transaction = Addressed(AddressPolicy::fastReadOpcode, static_cast<uint32>(local));
			transaction.dummyCycles = static_cast<uint8>(fastReadDummyClocks);
			status = bus.Read(transaction, data.first(chunk));
			if (status != ResultStatus::ok) {
				return status;
			}

			data = data.subspan(chunk);
			position += chunk;
		}

		return ResultStatus::ok;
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

		status = CheckWritable(address.unit, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		status = WaitPartReady();
		if (status != ResultStatus::ok) {
			return status;
		}

		uint64 die = address.unit / DieBytes();
		uint32 local = static_cast<uint32>(address.unit - die * DieBytes());

		status = SelectDie(die);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = WriteEnable();
		if (status != ResultStatus::ok) {
			return status;
		}

		status = bus.Write(Addressed(AddressPolicy::programOpcode, local), data);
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

		return EraseUnit(address, geometry.eraseSize, AddressPolicy::sectorEraseOpcode, config.part->sectorEraseMaxMs);
	}


	// Starts the erase of the 32 KB block at address. The address must be the first byte of the block. A 4-byte build has no
	// 32 KB opcode, so it returns notSupported.
	ResultStatus EraseBlock32(RawFlashAddress address) {
		if (geometry.capacity == 0) {
			return ResultStatus::noInit;
		}

		if (AddressPolicy::block32EraseOpcode == 0) {
			return ResultStatus::notSupported;
		}

		return EraseUnit(address, block32Bytes, AddressPolicy::block32EraseOpcode, config.part->block32EraseMaxMs);
	}


	// Starts the erase of the 64 KB block at address. The address must be the first byte of the block.
	ResultStatus EraseBlock64(RawFlashAddress address) {
		if (geometry.capacity == 0) {
			return ResultStatus::noInit;
		}

		return EraseUnit(address, block64Bytes, AddressPolicy::block64EraseOpcode, config.part->block64EraseMaxMs);
	}


	// Writes status register 1 after a write enable, for the block protect bits. The part is busy for tW, and the next command
	// waits for it. A stacked part is notSupported (its protection is per die and is not decoded), and so is a part with CMP set.
	ResultStatus SetProtection(uint8 status1) {
		if (geometry.capacity == 0) {
			return ResultStatus::noInit;
		}

		if (geometry.dieCount > 1 || complementProtect) {
			return ResultStatus::notSupported;
		}

		ResultStatus status = WaitPartReady();
		if (status != ResultStatus::ok) {
			return status;
		}

		status = WriteEnable();
		if (status != ResultStatus::ok) {
			return status;
		}

		return bus.Write(Opcode(opcodeWriteStatus1), std::span<const uint8>(&status1, 1));
	}


	// Starts the chip erase. A stacked part erases one die with this command, so the whole-part erase is notSupported there.
	ResultStatus EraseAll() override {
		if (geometry.capacity == 0) {
			return ResultStatus::noInit;
		}

		if (geometry.dieCount > 1) {
			return ResultStatus::notSupported;
		}

		ResultStatus status = CheckChipEraseAllowed();
		if (status != ResultStatus::ok) {
			return status;
		}

		status = WaitPartReady();
		if (status != ResultStatus::ok) {
			return status;
		}

		status = WriteEnable();
		if (status != ResultStatus::ok) {
			return status;
		}

		status = bus.Command(Opcode(opcodeChipErase));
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
		ResultStatus status = WaitPartReady();
		if (status != ResultStatus::ok) {
			return status;
		}

		return bus.Command(Opcode(opcodePowerDown));
	}


	// Release from power down (ABh), then the release time.
	ResultStatus Wake() {
		ResultStatus status = bus.Command(Opcode(opcodeReleasePowerDown));
		System::DelayUs(releaseDelayUs);
		return status;
	}


	// Enable reset (66h) and reset (99h), back to back, then the reset time.
	ResultStatus Reset() {
		ResultStatus status = WaitPartReady();
		if (status != ResultStatus::ok) {
			return status;
		}

		status = bus.Command(Opcode(opcodeEnableReset));
		if (status != ResultStatus::ok) {
			return status;
		}

		status = bus.Command(Opcode(opcodeReset));
		System::DelayUs(resetDelayUs);
		return status;
	}


private:
	uint64 DieBytes() const {
		uint32 dies = geometry.dieCount == 0 ? 1 : geometry.dieCount;
		return geometry.capacity / dies;
	}


	// C2h with the die index as its one byte. Sent only on a stacked part, before an access to that die.
	ResultStatus SelectDie(uint64 die) {
		if (geometry.dieCount <= 1) {
			return ResultStatus::ok;
		}

		uint8 id = static_cast<uint8>(die);
		FlashTransaction transaction = Opcode(opcodeSelectDie);
		return bus.Write(transaction, std::span<const uint8>(&id, 1));
	}


	// A command with no address, on the chip select of Config::chipIndex.
	FlashTransaction Opcode(uint8 opcode) const {
		FlashTransaction transaction;
		transaction.opcode = opcode;
		transaction.chip = config.chipIndex;
		return transaction;
	}


	// A command with the policy's address bytes, the address being inside the die.
	FlashTransaction Addressed(uint8 opcode, uint32 localAddress) const {
		FlashTransaction transaction = Opcode(opcode);
		transaction.address = localAddress;
		transaction.addressBytes = AddressPolicy::addressBytes;
		return transaction;
	}


	static bool IsNoPart(const std::array<uint8, 3>& id) {
		return (id[0] == 0xFF && id[1] == 0xFF && id[2] == 0xFF) || (id[0] == 0x00 && id[1] == 0x00 && id[2] == 0x00);
	}


	// The part's 9Fh answer, in either of its ordering options.
	static bool IdMatches(const SpiNorChip& part, const std::array<uint8, 3>& id) {
		if (id == part.jedecId) {
			return true;
		}

		return part.alternateJedecId != std::array<uint8, 3>{} && id == part.alternateJedecId;
	}


	ResultStatus ReadId(std::array<uint8, 3>& id) {
		return bus.Read(Opcode(opcodeReadId), std::span<uint8>(id));
	}


	// The protected region of the block protect bits (SEC, TB and BP2 to BP0 of status register 1). The table is the datasheet's memory
	// protection table for CMP = 0 (W25Q128JV 7.1.15). SEC = 0 protects 256 KB, doubling for each step of BP from 1 to 6, and BP = 7
	// protects the whole array. SEC = 1 protects 4 KB, doubling for each step from 1 to 4; the codes 5 to 7 are not in the table, so they
	// protect the whole array. TB = 1 is the lower end of the array. Returns false when nothing is protected.
	static bool ProtectedRegion(uint8 status, uint64 capacity, uint64& start, uint64& end) {
		uint8 bp = static_cast<uint8>((status >> 2) & 0x07);
		bool sector = ((status >> 6) & 0x01) != 0;
		bool lower = ((status >> 5) & 0x01) != 0;

		if (bp == 0) {
			return false;
		}

		uint64 size = capacity;
		if (sector) {
			if (bp <= 4) {
				size = static_cast<uint64>(4096) << (bp - 1);
			}
		} else if (bp <= 6) {
			size = static_cast<uint64>(256u * 1024u) << (bp - 1);
		}

		if (size > capacity) {
			size = capacity;
		}

		start = lower ? 0 : capacity - size;
		end = start + size;
		return true;
	}


	// Starts the erase of one unit of unitBytes with the policy's opcode: the range and the alignment are checked, the protection
	// is read, and the part is selected and enabled before the command. The caller ends it with WaitReady.
	ResultStatus EraseUnit(RawFlashAddress address, uint32 unitBytes, uint8 opcode, uint32 maxMs) {
		if (geometry.capacity == 0) {
			return ResultStatus::noInit;
		}

		ResultStatus status = CheckRange(geometry, address, unitBytes);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (address.unit % unitBytes != 0) {
			return ResultStatus::invalidParameter;
		}

		status = CheckWritable(address.unit, unitBytes);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = WaitPartReady();
		if (status != ResultStatus::ok) {
			return status;
		}

		uint64 die = address.unit / DieBytes();
		uint32 local = static_cast<uint32>(address.unit - die * DieBytes());

		status = SelectDie(die);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = WriteEnable();
		if (status != ResultStatus::ok) {
			return status;
		}

		status = bus.Command(Addressed(opcode, local));
		if (status != ResultStatus::ok) {
			return status;
		}

		BeginOperation(maxMs);
		return ResultStatus::ok;
	}


	// accessError when the range lies in a protected region. The protection of a stacked part is per die and is not decoded: any
	// protection bit on it is notSupported. The complement table (CMP = 1) is not decoded either, so a part with it set takes no
	// writes.
	ResultStatus CheckWritable(uint64 start, uint64 length) {
		if (complementProtect) {
			return ResultStatus::notSupported;
		}

		uint8 status = 0;
		ResultStatus result = ReadStatus1(status);
		if (result != ResultStatus::ok) {
			return result;
		}

		if (geometry.dieCount > 1) {
			return (status & 0x7C) != 0 ? ResultStatus::notSupported : ResultStatus::ok;
		}

		uint64 protectedStart = 0;
		uint64 protectedEnd = 0;
		if (!ProtectedRegion(status, geometry.capacity, protectedStart, protectedEnd)) {
			return ResultStatus::ok;
		}

		bool overlaps = start < protectedEnd && protectedStart < start + length;
		return overlaps ? ResultStatus::accessError : ResultStatus::ok;
	}


	// A chip erase is refused while any block protect bit is set: the part ignores it (the chip erase needs an unprotected array).
	// The complement table is not decoded, so a part with it set takes no chip erase either.
	ResultStatus CheckChipEraseAllowed() {
		if (complementProtect) {
			return ResultStatus::notSupported;
		}

		uint8 status = 0;
		ResultStatus result = ReadStatus1(status);
		if (result != ResultStatus::ok) {
			return result;
		}

		return (status & 0x1C) != 0 ? ResultStatus::accessError : ResultStatus::ok;
	}


	ResultStatus ReadStatus1(uint8& status) {
		return bus.Read(Opcode(opcodeReadStatus1), std::span<uint8>(&status, 1));
	}


	ResultStatus ReadStatus2(uint8& status) {
		return bus.Read(Opcode(opcodeReadStatus2), std::span<uint8>(&status, 1));
	}


	ResultStatus WriteEnable() {
		return bus.Command(Opcode(opcodeWriteEnable));
	}


	// The BUSY bit of status 1. A status read is accepted while the part is busy, so the driver can always poll it.
	bool StatusBusy() {
		uint8 status = 0;
		if (ReadStatus1(status) != ResultStatus::ok) {
			return true;
		}

		return (status & statusBusy) != 0;
	}


	// Waits for the part to be ready before a command. The bound is the caller's, if set, then the maximum of the operation this
	// driver started, then the longest operation of the part, for a part left busy by a run before an MCU reset.
	ResultStatus WaitPartReady() {
		uint32 bound = config.busyTimeoutMs;
		if (bound == 0) {
			if (operationPending) {
				bound = pendingBoundMs;
			} else if (config.part != nullptr) {
				bound = config.part->chipEraseMaxMs;
			}
		}

		uint64 startMs = System::GetMs();
		while (StatusBusy()) {
			if (bound == 0 || Ticks::Exceeded(System::GetMs(), startMs, static_cast<uint64>(bound))) {
				return ResultStatus::timeout;
			}

			System::DelayMs(1);
		}

		operationPending = false;
		return ResultStatus::ok;
	}


	void BeginOperation(uint32 maxMs) {
		operationPending = true;
		pendingBoundMs = maxMs;
	}
};
