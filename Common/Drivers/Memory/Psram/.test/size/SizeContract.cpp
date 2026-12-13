#include <Drivers/Memory/RandomAccess/IRandomAccessMemory.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <span>

// The random-access memory contract alone: one stub behind IRandomAccessMemory, with the shared range check and no driver. The
// program calls the interface, so the virtual destructor and the vtable are in the image.


namespace {


class Memory : public IRandomAccessMemory {
public:
	uint32 GetCapacity() const override {
		return 16u * 1024u * 1024u;
	}


	ResultStatus Read(uint32 address, std::span<uint8> data) override {
		return CheckRange(GetCapacity(), address, data.size());
	}


	ResultStatus Write(uint32 address, std::span<const uint8> data) override {
		return CheckRange(GetCapacity(), address, data.size());
	}
};


}


uint64 SizeRun(const uint8* data, std::size_t length) {
	Memory memory;
	IRandomAccessMemory& ram = memory;
	uint8 buffer[16] = {};
	uint64 sum = static_cast<uint64>(ram.Read(data[0], std::span<uint8>(buffer))) + length;
	sum += static_cast<uint64>(ram.Write(data[0], std::span<const uint8>(buffer)));
	return sum;
}
