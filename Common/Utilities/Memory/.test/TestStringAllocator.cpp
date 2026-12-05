#include <VhalCheck.h>
#include <Utilities/Memory/Heap.h>
#include <Utilities/Memory/String.h>

#include "AllocatorDoubles.h"
#include "SimCheck.h"

#include <cstddef>
#include <cstdint>
#include <cstring>


// Host tests of the allocator that String uses for a substring and for a copy of its own text: the allocator of the output
// string when it has one, the allocator of the source string otherwise, and the refusal of each.


namespace {

using HeapString = Memory::String<0, Memory::FromHeap<>>;

// True when s holds exactly the text, with its terminator in place.
template <std::size_t Capacity, typename Policy>
bool TextIs(const Memory::String<Capacity, Policy>& s, const char* text) {
	const std::size_t expectedLength = std::strlen(text);
	if (s.Length() != expectedLength) {
		return false;
	}
	if (s.Data()[s.Length()] != '\0') {
		return false;
	}
	return std::memcmp(s.Data(), text, expectedLength) == 0;
}

}


void SubstrUsesOutputAllocatorWhenSourceRefuses() {
	std::uint8_t buffer[4096];
	Memory::Heap<> heap(buffer, sizeof(buffer));
	Memory::AllocatorOf<Memory::Heap<>> inner(heap);
	RefusingAllocator sourceAlloc(inner);
	MallocAllocator outAlloc;
	HeapString s("abcdef", &sourceAlloc);
	HeapString out(&outAlloc);

	sourceAlloc.refusing = true;
	VHAL_CHECK_EQ(s.Substr(1, out, 3), ResultStatus::ok);
	VHAL_CHECK(TextIs(out, "bcd"));
}


void SubstrIntoOutputWithoutAllocatorUsesSourceAllocator() {
	std::uint8_t buffer[4096];
	Memory::Heap<> heap(buffer, sizeof(buffer));
	Memory::AllocatorOf<Memory::Heap<>> inner(heap);
	RefusingAllocator alloc(inner);
	HeapString s("abcdef", &alloc);
	HeapString out;

	alloc.refusing = true;
	VHAL_CHECK(s.Substr(1, out, 3) != ResultStatus::ok);
	VHAL_CHECK(out.Empty());

	alloc.refusing = false;
	VHAL_CHECK_EQ(s.Substr(1, out, 3), ResultStatus::ok);
	VHAL_CHECK(TextIs(out, "bcd"));
}


void SubstrRefusedKeepsOutputText() {
	std::uint8_t buffer[4096];
	Memory::Heap<> heap(buffer, sizeof(buffer));
	Memory::AllocatorOf<Memory::Heap<>> inner(heap);
	RefusingAllocator outAlloc(inner);
	MallocAllocator sourceAlloc;
	HeapString s("abcdef", &sourceAlloc);
	HeapString out("xyz", &outAlloc);

	outAlloc.refusing = true;
	VHAL_CHECK(s.Substr(1, out, 3) != ResultStatus::ok);
	VHAL_CHECK(TextIs(out, "xyz"));
	VHAL_CHECK(TextIs(s, "abcdef"));
}


void SubstrIntoItselfWithWorkingAllocator() {
	MallocAllocator heap;
	HeapString s("abcdef", &heap);

	VHAL_CHECK_EQ(s.Substr(2, s, 3), ResultStatus::ok);
	VHAL_CHECK(TextIs(s, "cde"));
}


void AppendOwnPartRefusedKeepsText() {
	std::uint8_t buffer[4096];
	Memory::Heap<> heap(buffer, sizeof(buffer));
	Memory::AllocatorOf<Memory::Heap<>> inner(heap);
	RefusingAllocator alloc(inner);
	HeapString s("abcdef", &alloc);

	// The offset is volatile so that the compiler does not fold the source into the empty-text literal of Data() and warn about a
	// read past it; the string holds six characters.
	volatile std::size_t offset = 1;
	const char* part = s.Data() + offset;
	VHAL_CHECK(*part == 'b');

	alloc.refusing = true;
	VHAL_CHECK(s.Append(part) != ResultStatus::ok);
	VHAL_CHECK(TextIs(s, "abcdef"));
}


void InsertOwnPartWithWorkingAllocator() {
	MallocAllocator heap;
	HeapString s("abcdef", &heap);

	char* part = s.At(4);
	VHAL_CHECK(part != nullptr);
	VHAL_CHECK_EQ(s.Insert(0, part), ResultStatus::ok);
	VHAL_CHECK(TextIs(s, "efabcdef"));
}


int main() {
	SubstrUsesOutputAllocatorWhenSourceRefuses();
	SubstrIntoOutputWithoutAllocatorUsesSourceAllocator();
	SubstrRefusedKeepsOutputText();
	SubstrIntoItselfWithWorkingAllocator();
	AppendOwnPartRefusedKeepsText();
	InsertOwnPartWithWorkingAllocator();

	return VhalCheck::Finish("TestStringAllocator");
}
