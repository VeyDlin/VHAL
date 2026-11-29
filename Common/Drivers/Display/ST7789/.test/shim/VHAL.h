#pragma once
// Host stand-in for the VHAL umbrella header, for the ST7789 host tests. The shared shim supplies the System functions; this file
// declares the SPI bus and the pins the driver takes by reference. The tests subclass them to record what the panel receives.
#include "../../../../../../.test/shim/VHAL.h"
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstring>


class AGPIO {
public:
	enum class Mode : uint8 {
		Input,
		Output
	};

	struct Parameters {
		Mode mode;
	};

	virtual ~AGPIO() = default;

	virtual ResultStatus SetParameters(Parameters parameters) = 0;
	virtual void Set() = 0;
	virtual void Reset() = 0;
};


class ASPI {
public:
	virtual ~ASPI() = default;

	template <typename DataType>
	ResultStatus Write(DataType value) {
		uint8 bytes[sizeof(DataType)] = {};
		std::memcpy(bytes, &value, sizeof(DataType));
		return WriteBytes(bytes, sizeof(DataType));
	}

	template <typename DataType>
	ResultStatus WriteArray(const DataType* data, uint32 size) {
		return WriteBytes(reinterpret_cast<const uint8*>(data), static_cast<uint32>(size * sizeof(DataType)));
	}

	virtual ResultStatus WriteBytes(const uint8* data, uint32 size) = 0;

	virtual ResultStatus BeginWriteBytes(const uint8* data, uint32 size) {
		(void)data;
		(void)size;
		return ResultStatus::notSupported;
	}

	virtual ResultStatus WaitWriteBytes(uint32 timeoutMs) {
		(void)timeoutMs;
		return ResultStatus::notSupported;
	}

	virtual ResultStatus CheckDmaBuffer(const uint8* buffer, uint32 size) {
		(void)buffer;
		(void)size;
		return ResultStatus::ok;
	}
};
