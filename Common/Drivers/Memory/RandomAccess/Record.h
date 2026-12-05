#pragma once
#include <Drivers/Memory/RandomAccess/BumpAllocator.h>
#include <Drivers/Memory/RandomAccess/IRandomAccessMemory.h>
#include <Utilities/Result/Result.h>
#include <cstddef>
#include <span>
#include <type_traits>


// A record in a random-access memory. The constructor reserves the next free place for DataType in the allocator's range. A
// record that does not fit is not placed: GetAllocation() returns outOfRange, and every call on the record returns that status.
//
// A record is the persistent data of a firmware: settings that survive power-off. An EEPROM keeps it today, and an FRAM or an
// MRAM later, with no change to the record. A PSRAM works too, and costs nothing. NOR flash is not a target: it needs an erase, so
// records in flash come from a log store instead.
//
// Every call returns a status or a Result, so a bus error is never hidden. There is no conversion to the value and no
// assignment from it. The comparisons read the record and return Result<bool>. There is no increment or decrement: a
// read-modify-write is two bus transactions, and a power cut between them leaves the old or the new value.
namespace RandomAccess {
	template<typename DataType>
	struct Record {
		static_assert(std::is_trivially_copyable_v<DataType>, "RandomAccess::Record copies the bytes of DataType to the bus, so DataType must be trivially copyable");

	public:
		static constexpr uint32 dataSize = static_cast<uint32>(sizeof(DataType));


	private:
		IRandomAccessMemory *memory = nullptr;
		uint32 dataAddress = 0;
		ResultStatus allocation = ResultStatus::noInit;


	public:
		// A record that is not placed in any memory. Every call returns noInit.
		Record() = default;


		// Reserves the next free place for DataType in the allocator's memory and range. A conversion from a memory is not offered,
		// because it would reserve space without a name.
		explicit Record(BumpAllocator &allocator):
			memory(&allocator.GetMemory())
		{
			Result<uint32> address = allocator.Allocate(dataSize);

			if (address.IsOk()) {
				dataAddress = address.Value();
				allocation = ResultStatus::ok;
			} else {
				allocation = address.Error();
			}
		}


		// Binds the record to an address of a memory. The memory checks the range on each call.
		Record(IRandomAccessMemory &memoryRef, uint32 address):
			memory(&memoryRef),
			dataAddress(address),
			allocation(ResultStatus::ok)
		{

		}


		// The first byte of the record. An error when the record is not placed.
		Result<uint32> GetAddress() const {
			if (allocation != ResultStatus::ok) {
				return allocation;
			}

			return dataAddress;
		}


		ResultStatus GetAllocation() const {
			return allocation;
		}


		// Reads the record through the memory contract. A bus error is returned, never a zero value.
		Result<DataType> Get() {
			if (allocation != ResultStatus::ok) {
				return allocation;
			}

			DataType data{};
			ResultStatus status = memory->Read(
				dataAddress,
				std::span<uint8>(reinterpret_cast<uint8 *>(&data), dataSize)
			);

			return Result<DataType>::Capture(status, data);
		}


		// Writes the record through the memory contract. A refused write is the memory's status.
		ResultStatus Set(const DataType &data) {
			if (allocation != ResultStatus::ok) {
				return allocation;
			}

			return memory->Write(
				dataAddress,
				std::span<const uint8>(reinterpret_cast<const uint8 *>(&data), dataSize)
			);
		}


		Result<bool> operator==(const DataType &other) {
			return Compare(other, [](const DataType &stored, const DataType &value) {
				return stored == value;
			});
		}


		Result<bool> operator!=(const DataType &other) {
			return Compare(other, [](const DataType &stored, const DataType &value) {
				return stored != value;
			});
		}


		Result<bool> operator<(const DataType &other) {
			return Compare(other, [](const DataType &stored, const DataType &value) {
				return stored < value;
			});
		}


		Result<bool> operator>(const DataType &other) {
			return Compare(other, [](const DataType &stored, const DataType &value) {
				return stored > value;
			});
		}


	private:
		template<typename Relation>
		Result<bool> Compare(const DataType &other, Relation relation) {
			Result<DataType> stored = Get();
			if (stored.IsErr()) {
				return stored.Error();
			}

			return relation(stored.Value(), other);
		}
	};
};
