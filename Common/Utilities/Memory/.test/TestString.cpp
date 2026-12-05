#include <cstdint>
#include <string_view>
#include <Utilities/Memory/Heap.h>
#include <Utilities/Memory/String.h>
#include "SimCheck.h"

namespace {

// A String over FromHeap with no allocator is empty. Its text is still terminated, and every growing call refuses with notReady.
void StringWithoutAllocatorRefuses() {
	Memory::String<8, Memory::FromHeap<>> text("hello");
	SIM_CHECK(text.Empty());
	SIM_CHECK(text.Append(" world") == ResultStatus::notReady);
	SIM_CHECK(text.Append('!') == ResultStatus::notReady);
	SIM_CHECK(text.Insert(0, "x") == ResultStatus::notReady);
	SIM_CHECK(text.Insert(0, 'x') == ResultStatus::notReady);
	SIM_CHECK(text.Data()[0] == '\0');
	SIM_CHECK(!text.Ready());

	Memory::String<8, Memory::FromHeap<>> sum = text + "tail";
	SIM_CHECK(sum.Empty());

	Memory::String<8, Memory::FromHeap<>> copy(text);
	SIM_CHECK(copy.Empty());
}

// A String with an allocator keeps its text in a block of that allocator and returns a view of it.
void StringKeepsTextInItsAllocator() {
	static uint8_t buffer[512];
	Memory::Heap<> heap(buffer, sizeof(buffer));
	Memory::AllocatorOf<Memory::Heap<>> adapter(heap);

	Memory::String<3, Memory::FromHeap<>> text("abc", &adapter);
	SIM_CHECK(text.Length() == 3);
	SIM_CHECK(text.Append("def") == ResultStatus::ok);
	SIM_CHECK(text.Length() == 6);
	SIM_CHECK(text.Find('d') == 3);
	SIM_CHECK(text.ToView() == std::string_view("abcdef"));
	SIM_CHECK(heap.UsedBytes() > 0);
}

// A String over a heap type keeps its text in that heap, and the text is freed with the string.
void StringOverHeapTypeUsesTheHeap() {
	static uint8_t buffer[512];
	Memory::Heap<> heap(buffer, sizeof(buffer));

	{
		Memory::String<3, Memory::FromHeap<Memory::Heap<>>> text("abc", &heap);
		SIM_CHECK(text.Length() == 3);
		SIM_CHECK(text.Append("def") == ResultStatus::ok);
		SIM_CHECK(text.Length() == 6);
		SIM_CHECK(text.ToView() == std::string_view("abcdef"));
		SIM_CHECK(heap.UsedBytes() > 0);

		Memory::String<3, Memory::FromHeap<Memory::Heap<>>> copy(text);
		SIM_CHECK(copy == text);
	}

	SIM_CHECK(heap.UsedBytes() == 0);
}

// The default String keeps its text in the object, needs no heap, and refuses a write past its capacity with filled.
void StringInsideIsStaticAndRefusesWhenFull() {
	Memory::String<3> text("abc");
	SIM_CHECK(text.Ready());
	SIM_CHECK(text.ToView() == std::string_view("abc"));
	SIM_CHECK(text.Append('d') == ResultStatus::filled);
	SIM_CHECK(text.Append("de") == ResultStatus::filled);
	SIM_CHECK(text.Insert(0, 'x') == ResultStatus::filled);
	SIM_CHECK(text.ToView() == std::string_view("abc"));
	SIM_CHECK(text.At(2) != nullptr);
	SIM_CHECK(*text.At(2) == 'c');
	SIM_CHECK(text.At(3) == nullptr);
	SIM_CHECK(text.At(4) == nullptr);
}

// A String too long for its static storage is empty: the constructor cannot report the failure.
void StringInsideTooLongIsEmpty() {
	Memory::String<3> text("abcdef");
	SIM_CHECK(text.Empty());
	SIM_CHECK(text.ToView() == std::string_view(""));
}

}

int main() {
	StringWithoutAllocatorRefuses();
	StringKeepsTextInItsAllocator();
	StringOverHeapTypeUsesTheHeap();
	StringInsideIsStaticAndRefusesWhenFull();
	StringInsideTooLongIsEmpty();
	return MemorySim::Finish("TestString");
}
