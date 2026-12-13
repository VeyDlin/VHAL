#pragma once
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>


// The SPI adapter of a probe: the calls the memory bus makes, with no effect. A read returns 0xFF, as an idle line does.
struct SizeSpi {
	void Continuous(bool enable) {
		(void)enable;
	}


	template<typename DataType>
	ResultStatus WriteArray(const DataType* buffer, uint32 size) {
		(void)buffer;
		(void)size;
		return ResultStatus::ok;
	}


	template<typename DataType>
	ResultStatus ReadArray(DataType* buffer, uint32 size) {
		for (uint32 index = 0; index < size; index++) {
			buffer[index] = static_cast<DataType>(0xFF);
		}
		return ResultStatus::ok;
	}
};
