#pragma once
#include <System/System.h>
#include <Utilities/Callback/Function.h>
#include <Utilities/CompileTime/FlatList.h>
#include <Utilities/Data/RegisterMap/RegisterMapBinding.h>
#include <Utilities/Data/RegisterMap/RegisterMapSources.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <utility>


// The I2C placement of one entry of a bound map: the entry's id, the I2C address of its first byte, its size in bytes, and whether its
// source can fail. An entry with no I2C placement has present false, and the checks and the lookups skip it.
struct I2cRegisterPlacement {
	uint16 id = 0;
	std::size_t address = 0;
	std::size_t size = 0;
	bool present = false;
	bool fallible = false;
};


// The placement of one merged entry of a bound map. A fallible source is kept, so the view can refuse it in a check.
template<typename Entry>
constexpr I2cRegisterPlacement I2cRegisterPlacementOf(const Entry& entry) {
	I2cRegisterPlacement placement{};
	placement.id = static_cast<uint16>(Entry::id);
	placement.address = entry.i2c.address;
	placement.size = sizeof(typename Entry::Value);
	placement.present = Entry::I2cStep::hasI2c;
	placement.fallible = Entry::I2cStep::hasI2c && RegisterMapReadCanFail<typename Entry::Source>();
	return placement;
}


// The placements of the entries of Bound, in the declaration order of the entries.
template<typename Bound, std::size_t... Indexes>
constexpr std::array<I2cRegisterPlacement, sizeof...(Indexes)> I2cRegisterPlacementsAt(std::index_sequence<Indexes...>) {
	return std::array<I2cRegisterPlacement, sizeof...(Indexes)>{
		I2cRegisterPlacementOf(FlatNth<Indexes, typename Bound::Merged::ListType>::Of(Bound::bound.list))...
	};
}


template<typename Bound>
constexpr std::array<I2cRegisterPlacement, Bound::Merged::count> I2cRegisterPlacements() {
	return I2cRegisterPlacementsAt<Bound>(std::make_index_sequence<Bound::Merged::count>{});
}


// True when no two present placements share a byte. Two values that share a byte cannot both be served at that address.
template<std::size_t Count>
constexpr bool I2cRegisterPlacementsDisjoint(const std::array<I2cRegisterPlacement, Count>& placements) {
	for (std::size_t first = 0; first < Count; first++) {
		for (std::size_t second = first + 1; second < Count; second++) {
			const I2cRegisterPlacement& one = placements[first];
			const I2cRegisterPlacement& other = placements[second];
			if (one.present && other.present && one.address < other.address + other.size && other.address < one.address + one.size) {
				return false;
			}
		}
	}
	return true;
}


// True when the last byte of every present placement is at or below lastAddress.
template<std::size_t Count>
constexpr bool I2cRegisterPlacementsWithin(const std::array<I2cRegisterPlacement, Count>& placements, std::size_t lastAddress) {
	for (std::size_t index = 0; index < Count; index++) {
		const I2cRegisterPlacement& placement = placements[index];
		if (placement.present && placement.address + placement.size - 1 > lastAddress) {
			return false;
		}
	}
	return true;
}


// The number of present placements: the most values one commit can write.
template<std::size_t Count>
constexpr std::size_t I2cRegisterPlacedCount(const std::array<I2cRegisterPlacement, Count>& placements) {
	std::size_t placed = 0;
	for (std::size_t index = 0; index < Count; index++) {
		if (placements[index].present) {
			placed++;
		}
	}
	return placed;
}


// True when a present placement reads through a source that can fail. The interrupt copies a value, so such a value is refused.
template<std::size_t Count>
constexpr bool I2cRegisterAnyFallible(const std::array<I2cRegisterPlacement, Count>& placements) {
	for (std::size_t index = 0; index < Count; index++) {
		if (placements[index].present && placements[index].fallible) {
			return true;
		}
	}
	return false;
}


// A bound register map served as the registers of an I2C slave, through any adapter's slave mode. A master writes a register pointer and
// data, and reads from the pointer. The pointer is AddressWidth bytes, high byte first. A write's data is cut into the values it covers
// and written in one batch of the map. The drops are all or nothing: a write that does not cover whole values, starts inside one, lands
// on an unmapped address, or is longer than MaxTransaction is dropped before any store, and counts in DroppedWrites. A batch that fails
// its checks writes nothing, since WriteBatch checks every record before it stores one. A set function that fails during the stores stops
// the batch, and the records before it stay written, as WriteBatch documents (RegisterMapBinding.h). The view does not undo them.
//
// Thread mode (CommitInInterrupt false): the interrupt only stores the write. The write is committed by Process, in a thread. An address
// match that comes while a write waits is held until Process has committed it, so the master waits for the commit. Interrupt mode
// commits the write in the STOP or the repeated START, inside the interrupt, and Process does nothing.
template<
	typename Bound,
	typename Adapter,
	ByteOrder Order = ByteOrder::big,
	uint8 AddressWidth = 1,
	std::size_t MaxTransaction = 32,
	bool CommitInInterrupt = false>
class I2cRegisterView {
public:
	Callback::Function<void(std::span<const uint16> ids)> onCommitted;
	// The adapter's error, called after the view has dropped the write that the error ended. The view sets the adapter's onError in Start,
	// so a user's handler goes here and not on the adapter.
	Callback::Function<void(typename Adapter::Error errorType)> onError;


private:
	static constexpr std::size_t placementCount = Bound::Merged::count;
	static constexpr std::array<I2cRegisterPlacement, placementCount> placements = I2cRegisterPlacements<Bound>();
	static constexpr std::size_t lastAddress = AddressWidth == 1 ? 0xFFU : 0xFFFFU;
	// A commit makes at most one record per value with a placement, so its stack arrays are sized by that count, up to MaxTransaction.
	static constexpr std::size_t placedCount = I2cRegisterPlacedCount<placementCount>(placements);
	static constexpr std::size_t recordCapacity = placedCount < MaxTransaction ? placedCount : MaxTransaction;

	static_assert(
		AddressWidth == 1 || AddressWidth == 2,
		"I2cRegisterView: AddressWidth is 1 or 2");
	static_assert(
		I2cRegisterPlacementsWithin<placementCount>(placements, lastAddress),
		"I2cRegisterView: with a one-byte address every placement and value end must stay at or below 0xFF");
	static_assert(
		I2cRegisterPlacementsDisjoint<placementCount>(placements),
		"I2cRegisterView: two values overlap on the I2C map");
	static_assert(
		!I2cRegisterAnyFallible<placementCount>(placements),
		"I2cRegisterView: a value read in the interrupt cannot be fallible");

	static constexpr uint8 unmappedByte = 0xFFU;

	Adapter& adapter;
	// The bytes of the transaction being received: the pointer, then the data. The data of a ready write waits here until Process.
	std::array<uint8, AddressWidth + MaxTransaction> receiveBuffer{};
	// The bytes of the read being served, filled at the address match.
	std::array<uint8, MaxTransaction> sendBuffer{};
	std::size_t receivedBytes = 0;
	bool receiveOverflowed = false;
	// Set for a write whose address match was not held: the adapter refused the hold while a write waited. Its bytes are not stored, and it
	// is dropped at its STOP, so the waiting write's buffer stays intact.
	bool receiveRefused = false;
	std::size_t sendIndex = 0;
	// The register address the master's next transaction starts at.
	std::size_t pointer = 0;
	bool writeInProgress = false;
	// Set by the interrupt last, once the write is complete. Process clears it after the commit.
	volatile bool writeReady = false;
	// Set when an address match was held, so Process releases it. Cleared inside a critical section before the release.
	volatile bool holdPending = false;
	// The interrupt writes these and the thread reads them, so they are volatile. A 32-bit read or write is a single access on the targets,
	// so a reader sees a whole value; each increment runs in a critical section, since a read-modify-write is not one access.
	volatile uint32 droppedWrites = 0;
	volatile uint32 rejectedBatches = 0;
	volatile ResultStatus lastStatus = ResultStatus::ok;


public:
	explicit I2cRegisterView(Adapter& adapterToView) : adapter(adapterToView) {
	}


	// Sets the callbacks of the adapter and turns its slave listen on. In thread mode the adapter must hold the bus after an address
	// match, so an adapter that cannot returns notSupported and stays off.
	ResultStatus Start() {
		if (!CommitInInterrupt && !adapter.SupportsSlaveHold()) {
			return ResultStatus::notSupported;
		}
		adapter.SetOnSlaveAddressMatch([this](bool isRead) {
			OnSlaveAddressMatch(isRead);
		});
		adapter.SetOnSlaveRead([this](uint8 data) {
			OnSlaveRead(data);
		});
		adapter.SetOnSlaveWrite([this]() -> uint8 {
			return OnSlaveWrite();
		});
		adapter.SetOnSlaveStop([this](bool) {
			OnSlaveStop();
		});
		adapter.SetOnError([this](typename Adapter::Error errorType) {
			OnSlaveError(errorType);
		});
		return adapter.SetSlaveListen(true);
	}


	// Turns the slave listen off. The callbacks stay set.
	ResultStatus Stop() {
		return adapter.SetSlaveListen(false);
	}


	// Sets the committed hook. The adapter's setters run in a critical section, and so does this one, since the interrupt reads the hook.
	void SetOnCommitted(Callback::Function<void(std::span<const uint16> ids)> handler) {
		System::CriticalSection(true);
		onCommitted = handler;
		System::CriticalSection(false);
	}


	// Thread mode: commits a ready write, then releases the held address match if there is one. Interrupt mode does nothing.
	void Process() {
		if constexpr (CommitInInterrupt) {
			return;
		} else {
			// The ready flag is read after the interrupt sets it, so the buffer is complete when the commit reads it.
			if (writeReady) {
				CommitWrite();
				writeReady = false;
			}

			// The held flag is taken under a critical section, so an address match cannot be held between the read and the release.
			System::CriticalSection(true);
			bool wasHeld = holdPending;
			holdPending = false;
			System::CriticalSection(false);

			if (wasHeld) {
				adapter.ReleaseSlave();
			}
		}
	}


	// The writes dropped: a write that is not whole, is unmapped, or is longer than MaxTransaction, and a write with a partial pointer.
	uint32 DroppedWrites() const {
		return droppedWrites;
	}


	// The batches the map refused. A refused batch writes nothing.
	uint32 RejectedBatches() const {
		return rejectedBatches;
	}


	// The status of the last commit or the last failed read.
	ResultStatus LastStatus() const {
		return lastStatus;
	}


private:
	// The index of the present placement that holds address, or placementCount when no value holds it.
	static std::size_t PlacementContaining(std::size_t address) {
		for (std::size_t index = 0; index < placementCount; index++) {
			const I2cRegisterPlacement& placement = placements[index];
			if (placement.present && address >= placement.address && address < placement.address + placement.size) {
				return index;
			}
		}
		return placementCount;
	}


	// A repeated START ends the write before it. In thread mode a match that comes while a write waits is held, and Process serves it
	// after the commit. If the adapter refuses the hold, the match is not held and the waiting write stays for Process: a read is served
	// from the map as it stands, and a write is dropped at its STOP. Otherwise the match starts a read, or a write.
	void OnSlaveAddressMatch(bool isRead) {
		if (writeInProgress) {
			FinishWrite();
		}

		if (!CommitInInterrupt && writeReady) {
			ResultStatus holdStatus = adapter.HoldSlave();
			if (holdStatus == ResultStatus::ok) {
				holdPending = true;
				return;
			}

			lastStatus = holdStatus;
			if (isRead) {
				PrepareRead();
			} else {
				// The waiting write's receive state stays as it is: only the refusal is recorded, so BeginWrite does not run.
				writeInProgress = true;
				receiveRefused = true;
			}
			return;
		}

		if (isRead) {
			PrepareRead();
		} else {
			BeginWrite();
		}
	}


	void BeginWrite() {
		receivedBytes = 0;
		receiveOverflowed = false;
		receiveRefused = false;
		writeInProgress = true;
	}


	// Stores a received byte. A byte past the buffer marks the write overflowed. The buffer is not touched while a write waits for Process,
	// nor by a refused write.
	void OnSlaveRead(uint8 data) {
		if (writeReady || receiveRefused) {
			return;
		}

		if (receivedBytes < receiveBuffer.size()) {
			receiveBuffer[receivedBytes] = data;
			receivedBytes++;
		} else {
			receiveOverflowed = true;
		}
	}


	// Returns the next byte of the read. A byte past the buffer is 0xFF, as is a byte of an unmapped address.
	uint8 OnSlaveWrite() {
		if (sendIndex >= MaxTransaction) {
			return unmappedByte;
		}

		uint8 data = sendBuffer[sendIndex];
		sendIndex++;
		return data;
	}


	void OnSlaveStop() {
		if (writeInProgress) {
			FinishWrite();
		}
	}


	// An adapter error ends the transfer it is in, and no stop or end of transfer follows it (ruling 35, I2cAdapter.h). The write being
	// received is dropped here, so the next address match does not finish it and commit its bytes. The user's hook runs last.
	void OnSlaveError(typename Adapter::Error errorType) {
		if (writeInProgress) {
			writeInProgress = false;
			receiveRefused = false;
			CountDroppedWrite();
		}

		if (onError) {
			onError(errorType);
		}
	}


	// Ends the write that is being received. Its pointer bytes set the pointer, and its data is committed in the interrupt or left ready
	// for Process. A write with a partial pointer is dropped and leaves the pointer alone.
	void FinishWrite() {
		writeInProgress = false;
		if (receiveRefused) {
			receiveRefused = false;
			CountDroppedWrite();
			return;
		}

		if (receivedBytes == 0) {
			return;
		}

		if (receivedBytes < AddressWidth) {
			CountDroppedWrite();
			return;
		}

		pointer = ParsePointer();
		if (receivedBytes == AddressWidth) {
			return;
		}

		if constexpr (CommitInInterrupt) {
			CommitWrite();
		} else {
			writeReady = true;
		}
	}


	// The pointer bytes of the receive buffer, high byte first.
	std::size_t ParsePointer() const {
		std::size_t value = 0;
		for (std::size_t index = 0; index < AddressWidth; index++) {
			value = (value << 8) | receiveBuffer[index];
		}
		return value;
	}


	// Cuts the data of the write into one record per value, from the pointer upward, and writes the records in one batch. Every value the
	// data reaches must be covered whole, and the data must not overflow; a drop writes nothing. The records and the ids are on the stack, so
	// the commit uses recordCapacity ByteRecords and recordCapacity 16-bit ids; in interrupt mode that is the interrupt stack. A batch that
	// WriteBatch refuses writes nothing and counts as rejected.
	void CommitWrite() {
		if (receiveOverflowed) {
			CountDroppedWrite();
			return;
		}

		std::size_t dataEnd = pointer + (receivedBytes - AddressWidth);
		std::array<ByteRecord, recordCapacity> records{};
		std::array<uint16, recordCapacity> ids{};
		std::size_t recordCount = 0;
		std::size_t address = pointer;
		while (address < dataEnd) {
			std::size_t index = PlacementContaining(address);
			bool isWhole = index < placementCount && placements[index].address == address && address + placements[index].size <= dataEnd;
			if (!isWhole) {
				CountDroppedWrite();
				return;
			}

			const I2cRegisterPlacement& placement = placements[index];
			records[recordCount] = ByteRecord{
				placement.id,
				0,
				std::span<const uint8>(receiveBuffer.data() + AddressWidth + (address - pointer), placement.size)
			};
			ids[recordCount] = placement.id;
			recordCount++;
			address += placement.size;
		}

		ResultStatus status = Bound::template WriteBatch<Order>(std::span<const ByteRecord>(records.data(), recordCount));
		lastStatus = status;
		if (status != ResultStatus::ok) {
			CountRejectedBatch();
			return;
		}

		if (onCommitted) {
			onCommitted(std::span<const uint16>(ids.data(), recordCount));
		}
	}


	// Counts a dropped write. The interrupt and Process both count, so the increment runs in a critical section.
	void CountDroppedWrite() {
		System::CriticalSection(true);
		droppedWrites = droppedWrites + 1;
		System::CriticalSection(false);
	}


	// Counts a refused batch, in the same critical section as a dropped write.
	void CountRejectedBatch() {
		System::CriticalSection(true);
		rejectedBatches = rejectedBatches + 1;
		System::CriticalSection(false);
	}


	// Fills the send buffer from the pointer upward, one batch read per value, up to MaxTransaction bytes. A byte of an unmapped address
	// and a byte that the read refuses are 0xFF. The pointer does not move.
	void PrepareRead() {
		sendIndex = 0;
		std::size_t offset = 0;
		while (offset < MaxTransaction) {
			std::size_t address = pointer + offset;
			std::size_t index = PlacementContaining(address);
			if (index == placementCount) {
				sendBuffer[offset] = unmappedByte;
				offset++;
				continue;
			}

			const I2cRegisterPlacement& placement = placements[index];
			std::size_t inside = address - placement.address;
			std::size_t count = std::min(placement.size - inside, MaxTransaction - offset);
			ResultStatus status = Bound::template ReadBytes<Order>(placement.id, inside, std::span<uint8>(sendBuffer.data() + offset, count));
			if (status != ResultStatus::ok) {
				lastStatus = status;
				for (std::size_t filled = 0; filled < count; filled++) {
					sendBuffer[offset + filled] = unmappedByte;
				}
			}
			offset += count;
		}
	}
};
