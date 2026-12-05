#pragma once
#include <Drivers/Memory/RandomAccess/IRandomAccessMemory.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <span>


// A byte memory behind the random-access contract, for the checks of the allocator and Record<T>. The array starts cleared, so a
// byte that a test did not write reads 0.
class FakeMemory : public IRandomAccessMemory {
public:
	static constexpr uint32 capacityBytes = 64;

	uint8 bytes[capacityBytes] = {};
	bool initialized = true;
	uint32 readCalls = 0;
	uint32 writeCalls = 0;


	uint32 GetCapacity() const override {
		return initialized ? capacityBytes : 0;
	}


	ResultStatus Read(uint32 address, std::span<uint8> data) override {
		ResultStatus status = CheckRange(GetCapacity(), address, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		readCalls++;
		for (std::size_t index = 0; index < data.size(); index++) {
			data[index] = bytes[static_cast<std::size_t>(address) + index];
		}

		return ResultStatus::ok;
	}


	ResultStatus Write(uint32 address, std::span<const uint8> data) override {
		ResultStatus status = CheckRange(GetCapacity(), address, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		writeCalls++;
		for (std::size_t index = 0; index < data.size(); index++) {
			bytes[static_cast<std::size_t>(address) + index] = data[index];
		}

		return ResultStatus::ok;
	}
};
