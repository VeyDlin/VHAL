#pragma once
#include <Protocols/VUB/Requests/Transfer.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>


// The pattern of the transfer commands of the requests demo (download and upload). The device serves the pattern for a download, and checks
// it for an upload; the PC does the same the other way round. Both compile this header, so the bytes are computed in one place. The source
// makes the bytes from the offset, so a transfer of any size needs no buffer of its size.
namespace Actuator {

// The byte of the pattern at an offset.
constexpr uint8 PatternByte(uint32 offset) {
	return static_cast<uint8>((offset * 167u + (offset >> 5)) & 0xFFu);
}


// The data of a transfer: size bytes of the pattern. Its tag is the size, which is all the pattern depends on.
class PatternSource : public VUB::ISource {
private:
	uint32 size = 0;


public:
	PatternSource() = default;


	explicit PatternSource(uint32 sizeBytes) :
		size(sizeBytes)
	{
	}


	uint32 Size() const override {
		return size;
	}


	uint32 Tag() const override {
		return size;
	}


	ResultStatus Read(uint32 offset, std::span<uint8> bytes) override {
		if (offset > size || bytes.size() > static_cast<std::size_t>(size - offset)) {
			return ResultStatus::outOfRange;
		}

		for (std::size_t index = 0; index < bytes.size(); index++) {
			bytes[index] = PatternByte(offset + static_cast<uint32>(index));
		}

		return ResultStatus::ok;
	}
};

}
