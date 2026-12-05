#pragma once
#include <VHAL.h>
#include <Drivers/Bus/FlashBus/IFlashBus.h>
#include <Drivers/Memory/EEPROM/SpiEepromChip.h>
#include <Drivers/Memory/RandomAccess/IRandomAccessMemory.h>
#include <Utilities/Time/Ticks.h>
#include <cstddef>
#include <span>


// A serial EEPROM of the 25xx and M95 families behind the random-access memory contract. The memory bus (IFlashBus) carries the bytes,
// and a part (SpiEepromChip, in IC/) gives the geometry, the write cycle, the block protect table and the clock of each supply range.
// The commands are READ (03h), WRITE (02h), WREN (06h), RDSR (05h) and WRSR (01h). The part with a 9-bit address takes its A8 bit in
// bit 3 of the READ and WRITE opcodes.
//
//   EEPROM::SpiEeprom::Config config{ .part = &SpiEepromIC::Microchip25xx256, .supplyMilliVolts = 4500, .clockHz = 10000000 };
//   EEPROM::SpiEeprom eeprom(bus, config);
//   ResultStatus status = eeprom.Init();
//
// Writes: a WREN goes before every page write, because the write enable latch clears after each write cycle. A write never crosses a
// page edge: the driver splits it there. Every write cycle the driver starts is waited for before the call returns, by polling the status
// register (RDSR) until WIP clears, or until the write cycle of the datasheet has passed. So a Read, Write or SetProtection sends no status
// read of its own, unless an earlier write cycle did not end: the flag cyclePending stays set from the WRITE or WRSR that starts a cycle
// until a wait sees WIP clear. Init waits for a cycle that is running at start, for example one left by a reset.
//
// A chip that does not answer may read its status as busy. Then Init returns timeout after the write cycle, and no write is sent.
//
// Protection: Init reads the block protect bits. A write whose last byte reaches the protected start is refused with readOnly before
// any bus call. The driver never changes the protection on its own; SetProtection writes the bits through WRSR, and it reads them back.
//
// Supply and clock: the supply in millivolts picks the highest range of the part whose minimum is at or below it. On a bus that can
// limit its clock (IFlashBus::CanLimitClock), every transaction carries that range's maximum as its clock limit, so the bus runs it at
// the lower of that and its own clock. On a bus that cannot limit its clock, the transactions carry no limit, and Init refuses a configured
// clock above the range maximum. The 25LC parts are rated from 2.5 V, so a supply below 2500 mV is not for them.
namespace EEPROM {
	class SpiEeprom: public IRandomAccessMemory {
	public:
		struct Config {
			const SpiEepromChip* part = nullptr;
			uint32 supplyMilliVolts = 0; // The board's supply. Init refuses zero and a supply below the first range of the part.
			uint32 clockHz = 0;          // The clock the bus runs at. Init refuses a clock above the range maximum on a bus that cannot limit it.
			uint8 chipIndex = 0;         // The chip select on the bus. Init refuses an index at or above ChipCount().
		};


	private:
		static constexpr uint8 opcodeRead = 0x03;
		static constexpr uint8 opcodeWrite = 0x02;
		static constexpr uint8 opcodeWriteEnable = 0x06;
		static constexpr uint8 opcodeReadStatus = 0x05;
		static constexpr uint8 opcodeWriteStatus = 0x01;
		static constexpr uint8 a8OpcodeBit = 0x08;
		static constexpr uint8 statusWip = 0x01;
		static constexpr uint8 statusKeptBits = 0xF0;      // Bits 7 to 4 are kept by a WRSR; bit 7 is the write-protect enable.
		static constexpr uint8 statusBlockShift = 2;
		static constexpr uint8 statusBlockMask = 0x03;

		IFlashBus& bus;
		Config config;
		uint32 capacity = 0;
		uint32 protectedFrom = 0;
		uint32 clockLimitHz = 0;
		uint8 lastStatus = 0;        // The status of the last wait: WIP clear, so the block protect and write-protect bits are the chip's.
		bool cyclePending = false;   // A WRITE or WRSR was sent and no wait has yet seen its write cycle end.


	public:
		SpiEeprom(IFlashBus& memoryBus, Config settings):
			bus(memoryBus),
			config(settings)
		{

		}


		// Two copies would hand out the same bytes, so an SpiEeprom is not copied.
		SpiEeprom(const SpiEeprom &) = delete;


		SpiEeprom &operator=(const SpiEeprom &) = delete;


		// Checks the configuration, waits for a write cycle that is running, then takes the block protect bits from the status it saw. Sets the
		// capacity and the writable range. invalidParameter for a missing part, a bad chip index, a zero or too low supply, a geometry the driver
		// cannot address, a zero write cycle or clock limit, and a configured clock above the range maximum on a bus that cannot limit its clock.
		// Every refusal is made before the bus is called. timeout when the chip stays busy past the write cycle, which a chip that does not
		// answer does.
		ResultStatus Init() {
			uint32 limitHz = 0;
			ResultStatus status = CheckConfig(limitHz);
			if (status != ResultStatus::ok) {
				return status;
			}

			clockLimitHz = limitHz;
			status = WaitForWriteCycle();
			if (status != ResultStatus::ok) {
				return status;
			}

			protectedFrom = config.part->protectedStart[BlockProtectOf(lastStatus)];
			capacity = config.part->capacity;
			return ResultStatus::ok;
		}


		uint32 GetCapacity() const override {
			return capacity;
		}


		// The part of the array that accepts records: from byte 0 to the protected start of the current block protect code, or the whole
		// capacity when nothing is protected. Before Init it is empty.
		MemoryRange GetWritableRange() const {
			return MemoryRange{ 0, protectedFrom };
		}


		// Reads data.size() bytes at address, in one READ command. A read waits first only when an earlier write cycle did not end.
		ResultStatus Read(uint32 address, std::span<uint8> data) override {
			if (capacity == 0) {
				return ResultStatus::noInit;
			}

			ResultStatus range = CheckRange(capacity, address, data.size());
			if (range != ResultStatus::ok) {
				return range;
			}

			if (data.empty()) {
				return ResultStatus::ok;
			}

			ResultStatus waited = WaitIfPending();
			if (waited != ResultStatus::ok) {
				return waited;
			}

			return bus.Read(Addressed(opcodeRead, address), data);
		}


		// Writes data.size() bytes at address. The write is split at page edges, and each page is followed by the wait for its own write
		// cycle. The first failure stops the write and is returned.
		ResultStatus Write(uint32 address, std::span<const uint8> data) override {
			if (capacity == 0) {
				return ResultStatus::noInit;
			}

			ResultStatus range = CheckRange(capacity, address, data.size());
			if (range != ResultStatus::ok) {
				return range;
			}

			if (data.empty()) {
				return ResultStatus::ok;
			}

			// A write whose last byte reaches the protected part is refused whole, before the bus is called.
			uint64 lastByte = static_cast<uint64>(address) + data.size() - 1;
			if (lastByte >= protectedFrom) {
				return ResultStatus::readOnly;
			}

			ResultStatus result = WaitIfPending();
			if (result != ResultStatus::ok) {
				return result;
			}

			uint32 position = address;
			while (!data.empty()) {
				std::size_t chunk = ChunkBytes(position, data.size());

				result = WriteEnable();
				if (result != ResultStatus::ok) {
					return result;
				}

				cyclePending = true;
				result = bus.Write(Addressed(opcodeWrite, position), data.first(chunk));
				if (result != ResultStatus::ok) {
					return result;
				}

				result = WaitForWriteCycle();
				if (result != ResultStatus::ok) {
					return result;
				}

				data = data.subspan(chunk);
				position += static_cast<uint32>(chunk);
			}

			return ResultStatus::ok;
		}


		// Writes the block protect bits through WRSR, keeping bits 7 to 4, and reads them back after the write cycle. The writable range
		// follows the bits the chip holds. invalidParameter for a code above 3 (no bus call). readOnly when the chip kept the old bits, for
		// example when its write-protect pin is low and bit 7 is set.
		ResultStatus SetProtection(uint8 blockProtect) {
			if (capacity == 0) {
				return ResultStatus::noInit;
			}

			if (blockProtect > statusBlockMask) {
				return ResultStatus::invalidParameter;
			}

			ResultStatus result = WaitIfPending();
			if (result != ResultStatus::ok) {
				return result;
			}

			uint8 value = static_cast<uint8>((lastStatus & statusKeptBits) | (blockProtect << statusBlockShift));
			result = WriteEnable();
			if (result != ResultStatus::ok) {
				return result;
			}

			cyclePending = true;
			result = bus.Write(Opcode(opcodeWriteStatus), std::span<const uint8>(&value, 1));
			if (result != ResultStatus::ok) {
				return result;
			}

			result = WaitForWriteCycle();
			if (result != ResultStatus::ok) {
				return result;
			}

			uint8 applied = BlockProtectOf(lastStatus);
			protectedFrom = config.part->protectedStart[applied];
			return applied == blockProtect ? ResultStatus::ok : ResultStatus::readOnly;
		}


	private:
		// The block protect code (BP1:BP0) of a status register value.
		static uint8 BlockProtectOf(uint8 status) {
			return static_cast<uint8>((status >> statusBlockShift) & statusBlockMask);
		}


		// The checks made before any bus call: the part and the chip index, the supply, the geometry the three address widths can reach, a
		// non-zero write cycle and clock, and the clock limit on a bus that cannot limit its clock. limitHz is the maximum of the supply range.
		ResultStatus CheckConfig(uint32& limitHz) const {
			if (config.part == nullptr || config.chipIndex >= bus.ChipCount()) {
				return ResultStatus::invalidParameter;
			}

			const SpiEepromChip& part = *config.part;
			std::size_t range = 0;
			if (config.supplyMilliVolts == 0 || !SupplyRange(part, config.supplyMilliVolts, range)) {
				return ResultStatus::invalidParameter;
			}

			if (part.capacity == 0 || part.pageBytes == 0 || (part.pageBytes & (part.pageBytes - 1)) != 0) {
				return ResultStatus::invalidParameter;
			}

			if (part.addressBytes == 0 || part.addressBytes > 3) {
				return ResultStatus::invalidParameter;
			}

			if (part.addressBit8InOpcode && part.addressBytes != 1) {
				return ResultStatus::invalidParameter;
			}

			// The address the opcode and the address bytes can carry: 8 bits per byte, and one more for A8.
			uint64 addressBits = 8u * static_cast<uint64>(part.addressBytes) + (part.addressBit8InOpcode ? 1u : 0u);
			if (static_cast<uint64>(part.capacity) > (static_cast<uint64>(1) << addressBits)) {
				return ResultStatus::invalidParameter;
			}

			if (part.writeCycleMs == 0 || config.clockHz == 0) {
				return ResultStatus::invalidParameter;
			}

			// A zero limit would send no clock limit at all, so a part table without a clock is refused.
			limitHz = part.supplies[range].maxClockHz;
			if (limitHz == 0) {
				return ResultStatus::invalidParameter;
			}

			if (!bus.CanLimitClock() && config.clockHz > limitHz) {
				return ResultStatus::invalidParameter;
			}

			return ResultStatus::ok;
		}


		// The highest used range of the part whose minimum is at or below the supply. An unused entry (a zero clock) is skipped. False when
		// the supply is below the first range.
		static bool SupplyRange(const SpiEepromChip& part, uint32 milliVolts, std::size_t& range) {
			for (std::size_t candidate = part.supplies.size(); candidate > 0; candidate--) {
				const SpiEepromSupply& supply = part.supplies[candidate - 1];
				if (supply.maxClockHz == 0) {
					continue;
				}

				if (milliVolts >= supply.minMilliVolts) {
					range = candidate - 1;
					return true;
				}
			}

			return false;
		}


		// The clock limit of every transaction: the range maximum on a bus that can limit its clock, and none (0) on a bus that cannot.
		uint32 Limit() const {
			if (!bus.CanLimitClock()) {
				return 0;
			}

			return clockLimitHz;
		}


		// A command with no address.
		FlashTransaction Opcode(uint8 opcode) const {
			FlashTransaction transaction;
			transaction.opcode = opcode;
			transaction.chip = config.chipIndex;
			transaction.maxClockHz = Limit();
			return transaction;
		}


		// A command with the address of the part. On a part with A8 in the opcode, the address bit 8 goes into bit 3 of the opcode, and
		// the address byte is the low eight bits.
		FlashTransaction Addressed(uint8 opcode, uint32 address) const {
			uint8 code = opcode;
			uint32 sent = address;
			if (config.part->addressBit8InOpcode) {
				if ((address & 0x100u) != 0) {
					code = static_cast<uint8>(code | a8OpcodeBit);
				}

				sent = address & 0xFFu;
			}

			FlashTransaction transaction = Opcode(code);
			transaction.address = sent;
			transaction.addressBytes = config.part->addressBytes;
			return transaction;
		}


		ResultStatus WriteEnable() {
			return bus.Command(Opcode(opcodeWriteEnable));
		}


		// Waits for a write cycle the driver started and did not see end. Without one, nothing is sent.
		ResultStatus WaitIfPending() {
			if (!cyclePending) {
				return ResultStatus::ok;
			}

			return WaitForWriteCycle();
		}


		// Polls the status register until WIP clears, and keeps the status of the last poll in lastStatus. The last poll is made at the
		// deadline, so a chip that is ready at the datasheet time is not reported as a timeout. A wait that sees WIP clear clears cyclePending;
		// a timeout or a bus error leaves it set.
		ResultStatus WaitForWriteCycle() {
			uint64 deadline = System::GetMs() + config.part->writeCycleMs;

			while (true) {
				ResultStatus result = ReadStatus(lastStatus);
				if (result != ResultStatus::ok) {
					return result;
				}

				if ((lastStatus & statusWip) == 0) {
					cyclePending = false;
					return ResultStatus::ok;
				}

				if (Ticks::Reached(System::GetMs(), deadline)) {
					return ResultStatus::timeout;
				}

				System::DelayMs(1);
			}
		}


		ResultStatus ReadStatus(uint8& value) {
			return bus.Read(Opcode(opcodeReadStatus), std::span<uint8>(&value, 1));
		}


		// The bytes of a range that fit one page from position.
		std::size_t ChunkBytes(uint32 position, std::size_t remaining) const {
			uint32 offset = position % config.part->pageBytes;
			std::size_t room = config.part->pageBytes - offset;
			return remaining < room ? remaining : room;
		}
	};
};
