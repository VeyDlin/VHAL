#pragma once
#include <Drivers/Memory/RandomAccess/IRandomAccessMemory.h>
#include <Utilities/Buffer/CopyBytes.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <span>


// A random-access memory over a span the caller owns: memory the CPU addresses directly, such as internal RAM or a PSRAM that the
// cache maps into the address space. Read and Write are a range check and a CopyBytes, so no driver and no bus are involved. The view
// does not own the span; the caller keeps the memory alive for as long as the view is used. The capacity is the span's size, so the
// view is ready from its construction and needs no Init. A span larger than the 32-bit capacity of the contract is reachable only up
// to that clamp.
//
// Context: Read and Write are thread context only, like the contract. GetCapacity is constant and callable from any context.
// Range: the rule of IReadableMemory; an empty request at the capacity is ok and any other request past it is outOfRange.
//
//   std::array<uint8, 256> storage{};
//   MappedMemory memory(storage);
//   memory.Write(16, payload);
class MappedMemory : public IRandomAccessMemory {
private:
	static constexpr uint32 maxCapacity = 0xFFFFFFFFU;

	std::span<uint8> region;


public:
	explicit MappedMemory(std::span<uint8> memoryRegion) : region(memoryRegion) {
	}


	uint32 GetCapacity() const override {
		return region.size() > maxCapacity ? maxCapacity : static_cast<uint32>(region.size());
	}


	ResultStatus Read(uint32 address, std::span<uint8> data) override {
		ResultStatus status = CheckRange(GetCapacity(), address, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		std::span<uint8> source = region.subspan(address, data.size());
		CopyBytes(data.data(), source.data(), data.size());
		return ResultStatus::ok;
	}


	ResultStatus Write(uint32 address, std::span<const uint8> data) override {
		ResultStatus status = CheckRange(GetCapacity(), address, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		std::span<uint8> target = region.subspan(address, data.size());
		CopyBytes(target.data(), data.data(), data.size());
		return ResultStatus::ok;
	}
};
