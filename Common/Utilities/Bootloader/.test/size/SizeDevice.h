#pragma once
#include <Utilities/Bootloader/Loader/FLASHBootloader.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <utility>

// The bootloader of the size programs: a loader with the start and the erase of the simulator. The start answers without a jump, and
// the erase steps through the flash adapter's Erase. The constructor forwards its arguments to the loader the program names.


// The region of the size programs: the same as the bootloader tests use, in the flash of the shim.
constexpr uint32 SizeMemoryStart = 0x08010000UL;
constexpr uint32 SizeMemorySize = 0x00010000UL;
constexpr uint32 SizeEraseStep = 0x1000UL;


template<typename Base>
class SizeDevice : public Base {
public:
	template<typename... Args>
	explicit SizeDevice(Args&&... args) : Base(std::forward<Args>(args)...) { }


protected:
	virtual bool OnCheckBootloaderRequest() const override {
		return true;
	}


	virtual bool OnStartApplication() override {
		return true;
	}


	virtual ResultStatus OnEraseIteration(uint32 address, uint32 endAddress, uint32 /*iteration*/, uint32& bytesErased) override {
		uint32 chunk = endAddress - address;
		if (chunk > SizeEraseStep) {
			chunk = SizeEraseStep;
		}

		ResultStatus status = this->flashAdapter.Erase(address, chunk);
		if (status != ResultStatus::ok) {
			return status;
		}

		bytesErased = chunk;

		if (address + chunk >= endAddress) {
			return ResultStatus::ok;
		}

		return ResultStatus::inProgress;
	}
};
