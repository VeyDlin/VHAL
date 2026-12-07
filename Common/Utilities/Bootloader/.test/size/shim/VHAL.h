#pragma once
// Stand-in for the VHAL umbrella header, for the bootloader size programs only. The bootloader and the CompactStreamingProtocol header
// include it, and the real one selects a port, which a probe compile does not have. It holds the flash the loaders call, with no
// effect, and the System functions they reach, as stubs. The flash has no memory: the size of the bootloader is the code, not the data.
#include <System/System.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>

// The size programs measure the single-core form of a ring: a probe compile has no port, and the one core is the case the ring's
// compiler-fence form serves.
#define VHAL_SINGLE_CORE


// A port FLASH adapter for the size probes: the calls the loaders make, with no effect. Reads return 0xFF, as an erased flash does.
class SizeFlash {
public:
	enum class FlashProtectionLevel {
		Level0,
		Level1,
		Level2,
		Unknown
	};

	struct Parameters {
		uint32 startAddress = 0;
		uint32 endAddress = 0;
	};


	Parameters parameters;


	Parameters GetParameters() {
		return parameters;
	}


	ResultStatus SetParameters(const Parameters& value) {
		parameters = value;
		return ResultStatus::ok;
	}


	ResultStatus Unlock() {
		return ResultStatus::ok;
	}


	ResultStatus Lock() {
		return ResultStatus::ok;
	}


	ResultStatus Read(const uint8* source, std::span<uint8> data) {
		(void)source;
		for (std::size_t index = 0; index < data.size(); index++) {
			data[index] = 0xFF;
		}
		return ResultStatus::ok;
	}


	ResultStatus WriteData(uint32* target, const uint8* data, std::size_t size) {
		(void)target;
		(void)data;
		(void)size;
		return ResultStatus::ok;
	}


	bool IsReadProtected() const {
		return false;
	}


	FlashProtectionLevel GetProtectionLevel() const {
		return FlashProtectionLevel::Level0;
	}


	ResultStatus DisableReadProtection() {
		return ResultStatus::ok;
	}


	ResultStatus Erase(uint32 address, uint32 size) {
		(void)address;
		(void)size;
		return ResultStatus::ok;
	}
};


using AFLASH = SizeFlash;


// The clock of the size programs. Each read advances it, so the value is not known at compile time.
inline volatile uint64 sizeClock = 0;


inline uint64 System::GetMs() {
	sizeClock = sizeClock + 1;
	return sizeClock;
}


inline void System::Reset() {
}


inline void System::CriticalSection(bool isEnable) {
	(void)isEnable;
}


inline void System::Abort(const char* message, const char* file, uint32 line) {
	(void)message;
	(void)file;
	(void)line;
	for (;;) {
	}
}
