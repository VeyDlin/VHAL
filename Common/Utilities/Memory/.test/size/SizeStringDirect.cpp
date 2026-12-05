#include <Utilities/DataTypes.h>
#include <Utilities/Memory/Heap.h>
#include <Utilities/Memory/String.h>
#include <cstddef>

// One size program of a String over a heap type: a text is built, appended, and each character is read.


void System::Abort(const char*, const char*, uint32) {
}


bool System::IsInterrupt() {
	return false;
}


static uint8 sizeArena[512];
static Memory::Heap<> sizeHeap(sizeArena, sizeof(sizeArena));


uint64 SizeRun(const uint8* data, std::size_t length) {
	Memory::String<8, Memory::FromHeap<Memory::Heap<>>> text("hello", &sizeHeap);
	text.Append(" world");
	text.Append(static_cast<char>('0' + (data[0] & 7)));

	uint64 sum = 0;
	for (std::size_t index = 0; index < text.Length(); index++) {
		sum += static_cast<uint64>(static_cast<uint8>(text[index]));
	}

	return sum + length;
}
