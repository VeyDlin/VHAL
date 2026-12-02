#include <Drivers/Memory/RawFlash/IRawFlash.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <span>

// The raw contract alone: one part behind IRawFlash, with the address and range check that its operations share, and no driver.
// The part is a stub whose operations do nothing; the program calls them through the interface.


namespace {


class RawPart : public IRawFlash {
public:
	RawFlashGeometry GetGeometry() const override {
		RawFlashGeometry geometry;
		geometry.capacity = 16u * 1024u * 1024u;
		geometry.programSize = 256;
		geometry.eraseSize = 4096;
		return geometry;
	}


	ResultStatus Identify(RawFlashIdentity& identity) override {
		(void)identity;
		return ResultStatus::notExist;
	}


	ResultStatus Read(RawFlashAddress address, std::span<uint8> data) override {
		return CheckRange(GetGeometry(), address, data.size());
	}


	ResultStatus Program(RawFlashAddress address, std::span<const uint8> data) override {
		(void)address;
		(void)data;
		return ResultStatus::notSupported;
	}


	ResultStatus Erase(RawFlashAddress address) override {
		(void)address;
		return ResultStatus::notSupported;
	}


	ResultStatus EraseAll() override {
		return ResultStatus::notSupported;
	}


	bool IsBusy() override {
		return false;
	}


	ResultStatus WaitReady(uint32 timeoutMs) override {
		(void)timeoutMs;
		return ResultStatus::ok;
	}
};


}


uint64 SizeRun(const uint8* data, std::size_t length) {
	RawPart part;
	IRawFlash& flash = part;
	RawFlashAddress address;
	address.unit = data[0];
	return static_cast<uint64>(flash.Read(address, std::span<uint8>()) == ResultStatus::ok) + length;
}
