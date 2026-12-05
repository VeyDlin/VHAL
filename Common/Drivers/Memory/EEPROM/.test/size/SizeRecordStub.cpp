#include <Drivers/Memory/RandomAccess/BumpAllocator.h>
#include <Drivers/Memory/RandomAccess/Record.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include "SizeStub.h"

// Record<T> over a memory with no driver, so the wrapper and its calls through the interface are measured without the EEPROM code.


uint64 SizeRun(const uint8* data, std::size_t length) {
	StubMemory memory;

	return SizeRecordRun(memory, MemoryRange{ 0, 64 }, data, length);
}
