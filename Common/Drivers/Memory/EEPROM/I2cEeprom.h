#pragma once
#include <VHAL.h>
#include <Drivers/Memory/RandomAccess/IRandomAccessMemory.h>
#include <Utilities/Time/Ticks.h>
#include <algorithm>
#include <span>


// A serial EEPROM on an I2C bus, behind the random-access memory contract. A chip class (IC/) gives the geometry and the 7-bit
// device address, and the driver moves the bytes with the page split and the write cycle that the chip needs. The 24xx family is
// the I2C one; the SPI (25xx) and Microwire (93xx) families are later drivers in this folder.
//
//   EEPROM::AT24C256C eeprom(i2c, false, false, false);   // 7-bit address 0x50
//   IRandomAccessMemory &memory = eeprom;
//   ResultStatus status = memory.Write(address, data);
//   ResultStatus read = memory.Read(address, buffer);
//
// Addresses: the I2C adapter takes 7-bit device addresses. The chip class adds its address pins to the base address. The adapter
// port builds the 8-bit control byte (for example 0xA0 for a write at address 0x50). The driver refuses a device address of 0x80
// or more before the bus is called.
//
// Writes: a write first waits for the write cycle of an earlier write, so a chip that is still busy is not written to. A write
// that crosses a page edge is split at the edge, and after each page the driver polls the device with a probe until it
// acknowledges, or until the datasheet write cycle time has passed. A device that does not answer in that time gives timeout,
// whether it is busy or absent. A write that touches the part the chip permanently protects is refused with readOnly before the
// bus is called, because the chip would ignore it and still acknowledge.
namespace EEPROM {
	// The geometry of a serial EEPROM, from its datasheet.
	struct Geometry {
		uint32 capacity = 0;        // Bytes in the device. The adapter takes a 16-bit address, so at most 65536.
		uint16 pageSize = 0;        // Bytes in one page. A write does not cross a page edge in one bus transaction.
		uint8 addressBytes = 0;     // Bytes in the word address, sent most significant first: 1 or 2. One byte reaches 256 bytes.
		uint32 writeCycleMs = 0;    // Datasheet maximum of one internal write cycle, in milliseconds.
		uint32 writeProtectedStart = 0; // First byte of the permanently write-protected part; 0 when the whole device is writable.
	};


	class I2cEeprom: public IRandomAccessMemory {
	public:
		virtual ~I2cEeprom() = default;


		// Two copies would hand out the same bytes, so an I2cEeprom is not copied.
		I2cEeprom(const I2cEeprom &) = delete;


		I2cEeprom &operator=(const I2cEeprom &) = delete;


		I2cEeprom(AI2C &i2cBus, uint8 address7, Geometry chipGeometry):
			i2c(&i2cBus),
			deviceAddress(address7),
			geometry(chipGeometry)
		{

		}


	private:
		AI2C *i2c = nullptr;
		uint8 deviceAddress = 0;
		Geometry geometry;


	public:
		// The capacity of the chip, which is the range the contract checks every call against.
		uint32 GetCapacity() const override {
			return geometry.capacity;
		}


		Geometry GetGeometry() const {
			return geometry;
		}


		// The part of the array that accepts records: from byte 0 to the permanently protected part, or the whole capacity when
		// the chip protects nothing. An allocator over this range never places a record in the protected part.
		MemoryRange GetWritableRange() const {
			uint32 end = geometry.writeProtectedStart == 0 ? geometry.capacity : geometry.writeProtectedStart;
			return MemoryRange{0, end};
		}


		// Whether the chip answers its address. The random-access contract has no readiness check, so a caller that needs one asks
		// the driver.
		ResultStatus IsMemoryReady() {
			ResultStatus usable = CheckUsable();
			if (usable != ResultStatus::ok) {
				return usable;
			}

			return i2c->CheckDevice(deviceAddress, 10);
		}


		// Reads data.size() bytes at address. A read may run across page edges, and the chip continues to the next page.
		ResultStatus Read(uint32 address, std::span<uint8> data) override {
			ResultStatus usable = CheckUsable();
			if (usable != ResultStatus::ok) {
				return usable;
			}

			ResultStatus range = CheckRange(geometry.capacity, address, data.size());
			if (range != ResultStatus::ok) {
				return range;
			}

			if (data.empty()) {
				return ResultStatus::ok;
			}

			return i2c->ReadByteArray(
				deviceAddress,
				static_cast<uint16>(address),
				geometry.addressBytes,
				data.data(),
				static_cast<uint32>(data.size())
			);
		}


		// Writes data.size() bytes at address. The write waits for an earlier write cycle, is split at page edges, and each page
		// write is followed by the wait for its own write cycle. The first failure stops the write and is returned.
		ResultStatus Write(uint32 address, std::span<const uint8> data) override {
			ResultStatus usable = CheckUsable();
			if (usable != ResultStatus::ok) {
				return usable;
			}

			ResultStatus range = CheckRange(geometry.capacity, address, data.size());
			if (range != ResultStatus::ok) {
				return range;
			}

			if (data.empty()) {
				return ResultStatus::ok;
			}

			// A chip ignores a write into its permanently write-protected part, so without this refusal the caller would see ok for
			// a write that never happened. A write that touches the part, even with its last byte, is refused whole before the bus
			// is called.
			uint32 lastAddress = address + static_cast<uint32>(data.size());
			if (geometry.writeProtectedStart != 0 && lastAddress > geometry.writeProtectedStart) {
				return ResultStatus::readOnly;
			}

			ResultStatus status = WaitForWriteCycle();
			if (status != ResultStatus::ok) {
				return status;
			}

			uint32 pageMask = static_cast<uint32>(geometry.pageSize) - 1;
			std::size_t written = 0;

			while (written < data.size()) {
				uint32 pageAddress = address + static_cast<uint32>(written);
				uint32 roomInPage = geometry.pageSize - (pageAddress & pageMask);
				std::size_t chunk = std::min(data.size() - written, static_cast<std::size_t>(roomInPage));

				// The port only reads the buffer, so the const is cast away for the call. A port that writes into the buffer
				// breaks this.
				status = i2c->WriteByteArray(
					deviceAddress,
					static_cast<uint16>(pageAddress),
					geometry.addressBytes,
					const_cast<uint8 *>(data.data() + written),
					static_cast<uint32>(chunk)
				);
				if (status != ResultStatus::ok) {
					return status;
				}

				status = WaitForWriteCycle();
				if (status != ResultStatus::ok) {
					return status;
				}

				written += chunk;
			}

			return ResultStatus::ok;
		}


	private:
		// The checks made before any bus call: a chip is attached, its 7-bit address is in range, and the geometry is one the
		// adapter can address. A zero page size would make the page mask meaningless, a capacity past 65536 bytes wraps the
		// 16-bit word address, and a one-byte word address reaches 256 bytes only. The page size must be a power of two, because
		// the page split uses a mask.
		ResultStatus CheckUsable() const {
			if (i2c == nullptr) {
				return ResultStatus::noInit;
			}

			if (deviceAddress >= 0x80) {
				return ResultStatus::badAddress;
			}

			if (geometry.capacity == 0 || geometry.capacity > 65536) {
				return ResultStatus::invalidParameter;
			}

			if (geometry.pageSize == 0) {
				return ResultStatus::invalidParameter;
			}

			if ((geometry.pageSize & (geometry.pageSize - 1)) != 0) {
				return ResultStatus::invalidParameter;
			}

			if (geometry.addressBytes == 0 || geometry.addressBytes > 2) {
				return ResultStatus::invalidParameter;
			}

			if (geometry.addressBytes == 1 && geometry.capacity > 256) {
				return ResultStatus::invalidParameter;
			}

			return ResultStatus::ok;
		}


		// Polls the device with a probe until it acknowledges. The last probe is made at the deadline, so a device that answers at
		// the datasheet time is not reported as a timeout. The limit is checked after each probe: a probe that blocks in the port
		// for the port's own timeout can pass the limit.
		ResultStatus WaitForWriteCycle() {
			uint64 deadline = System::GetMs() + geometry.writeCycleMs;

			while (true) {
				if (i2c->CheckDevice(deviceAddress, 1) == ResultStatus::ok) {
					return ResultStatus::ok;
				}

				if (Ticks::Reached(System::GetMs(), deadline)) {
					return ResultStatus::timeout;
				}

				System::DelayMs(1);
			}
		}
	};
};
