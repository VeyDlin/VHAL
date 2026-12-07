#pragma once
#include <Drivers/Memory/RandomAccess/IRandomAccessMemory.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <limits>
#include <span>


// How often a program may touch the same bytes between two erases.
enum class RewriteRule : uint8 {
	clearBits,      // A program ANDs into the old contents, so the same bytes can be programmed again (NOR, F4 flash).
	once            // A write unit is programmed once after its erase. The exception is all zeros (G0 and G4 flash).
};


// The geometry of a raw flash part, known once the part is initialised. NAND-only fields are in NandGeometry, not here.
struct RawFlashGeometry {
	uint64 capacity = 0;                // Bytes in the array. Zero before the part is initialised. Used for reporting and the range check.
	uint32 addressUnit = 1;             // Bytes in one address unit: 1 on NOR (the address is a byte), the page size on NAND (the address is a page).
	uint32 programSize = 0;             // Bytes in one program unit (a NOR page, a NAND page). A program never crosses it.
	uint32 eraseSize = 0;               // Bytes in the one uniform erase unit: a NOR 4 KB sector, a NAND block.
	uint32 dieCount = 1;                // Dies in the part. 1 for a single-die part; a multi-die part reports its dies.
	uint32 writeUnit = 1;               // Bytes in the smallest program: an address and a size are multiples of it. 8 on G0 and G4 (a double word).
	RewriteRule rewrite = RewriteRule::clearBits;   // Whether programmed data may be programmed again before its erase.
};


// An address in the part's own units. unit counts address units (bytes on NOR, pages on NAND); offset is the byte within that
// unit (the column on NAND). NOR uses offset 0 only; a nonzero offset is invalidParameter. Both fields are 32-bit.
struct RawFlashAddress {
	uint32 unit = 0;
	uint32 offset = 0;
};


// What the part says about itself.
struct RawFlashIdentity {
	uint8 manufacturer = 0;
	uint8 memoryType = 0;
	uint8 capacityCode = 0;
	bool sfdpPresent = false;   // The part's entry was built from its SFDP table (SpiNorChip::sfdp), so the table is the source of the entry.
};


// The contract of a part that is a byte array with erase units: SPI NOR now, and parallel NOR later. Its rules hold for every
// implementation. The read half is the shared IReadableMemory contract: GetCapacity and Read(uint32, span) are implemented here, and
// Read(uint32, span) forwards to Read(RawFlashAddress, span) at offset 0. The raw read keeps its own signature.
//
// Context: thread context only. Every call may block for a bounded time, and an interrupt must never call them.
// Erase before write: the caller erases; the part does not check.
// Start and wait: Program, Erase and EraseAll return once the part accepts the command. WaitReady ends the operation, so a
// caller that must not wait for a long erase polls with WaitReady(0) or IsBusy().
// Busy: a command sent while the part is busy waits for it up to the driver's bound, then returns timeout. It never sends a
// command the part would ignore.
// Initialisation: before a successful initialisation, GetGeometry returns capacity 0 and the calls return noInit.
// Geometry: constant once the part is initialised. Callable from any context.
// Addresses: every address is a RawFlashAddress in the part's unit. On NOR the unit is a byte and the offset is 0. The range
// check compares in 64 bits once per call, so the capacity fits; the driver's command math is 32-bit after that check.
class IRawFlash : public IReadableMemory {
public:
	using IReadableMemory::Read;


	virtual RawFlashGeometry GetGeometry() const = 0;


	// The capacity of the part as a 32-bit byte count, the width of the shared contract. A part above 4 GiB reports 4 GiB - 1, so a
	// byte at the very top of such a part is outside the shared read; the raw read still reaches it.
	uint32 GetCapacity() const override {
		uint64 capacity = GetGeometry().capacity;

		if (capacity > std::numeric_limits<uint32>::max()) {
			return std::numeric_limits<uint32>::max();
		}

		return static_cast<uint32>(capacity);
	}


	// The shared read of IReadableMemory. Before initialisation it is noInit. Otherwise the byte range is checked against the 32-bit
	// capacity, and the read goes to the raw read at offset 0.
	ResultStatus Read(uint32 address, std::span<uint8> data) override {
		uint32 capacity = GetCapacity();

		if (capacity == 0) {
			return ResultStatus::noInit;
		}

		ResultStatus status = IReadableMemory::CheckRange(capacity, address, data.size());

		if (status != ResultStatus::ok) {
			return status;
		}

		return Read(RawFlashAddress{address, 0}, data);
	}


	// Reads the identity from the part. The part must be named, and its ID must be the named part's: notRecognized when the part answers
	// but its ID is not the named part's, and notExist when no part answers on the bus. sfdpPresent is true for a named part built by
	// its SFDP table, and false for a part named from a datasheet entry (Identify does not read the SFDP table).
	virtual ResultStatus Identify(RawFlashIdentity& identity) = 0;


	// Reads data.size() bytes at address. The range must lie inside the capacity; outOfRange when it does not.
	virtual ResultStatus Read(RawFlashAddress address, std::span<uint8> data) = 0;


	// Starts a program of data at address and returns once the part accepts it. The range must lie inside one program unit
	// (invalidParameter otherwise). The part only clears bits: a byte programmed over data that is not erased keeps the AND of
	// the old and the new value, and no error is reported. The caller erases first. The driver sends write enable itself.
	// The caller ends the operation with WaitReady.
	virtual ResultStatus Program(RawFlashAddress address, std::span<const uint8> data) = 0;


	// Starts the erase of the erase unit at address and returns once the part accepts it. address must be the first byte of an
	// erase unit (invalidParameter otherwise). The caller ends the operation with WaitReady.
	virtual ResultStatus Erase(RawFlashAddress address) = 0;


	// Starts the erase of the whole part. notSupported where the part cannot do it. The caller ends it with WaitReady.
	virtual ResultStatus EraseAll() = 0;


	// True while a program or erase started by this driver is still running.
	virtual bool IsBusy() = 0;


	// Waits up to timeoutMs for the running operation. ok when none runs or it ends, timeout when it does not end in time.
	// A timeout of 0 only polls.
	virtual ResultStatus WaitReady(uint32 timeoutMs) = 0;


protected:
	// Not deleted through the base: the destructor is protected and non-virtual, so no deleting destructor (and no heap free) is linked
	// into a program that never deletes a raw flash through its base.
	~IRawFlash() = default;


	// Address and range checks shared by the drivers. The block adapter uses IBlockDevice::CheckRange for block ranges.
	static ResultStatus CheckRange(const RawFlashGeometry& geometry, RawFlashAddress address, uint64 size) {
		if (address.offset >= geometry.addressUnit) {
			return ResultStatus::invalidParameter;
		}

		uint64 start = static_cast<uint64>(address.unit) * geometry.addressUnit + address.offset;

		if (start > geometry.capacity || size > geometry.capacity - start) {
			return ResultStatus::outOfRange;
		}

		return ResultStatus::ok;
	}
};
