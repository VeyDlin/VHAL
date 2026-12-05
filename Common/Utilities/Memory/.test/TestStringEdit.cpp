#include <VhalCheck.h>
#include <Utilities/Memory/Heap.h>
#include <Utilities/Memory/String.h>

#include "AllocatorDoubles.h"
#include "SimCheck.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>


// Host tests of String editing and of String under a refusing allocator: erase, substring, appending the string to itself, and
// the text kept when a growing operation is refused. The heap strings start with no elements, as the old growing string did, so
// their growth steps are the ones the bounds below describe.


namespace {

using HeapString = Memory::String<0, Memory::FromHeap<>>;

// True when s holds exactly the text, with its terminator in place. Indexing Data()[Length()] is in bounds
// whenever the terminator is there, so a broken string fails the check rather than reading past its buffer.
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


void StringBasicOperations() {
	MallocAllocator heap;
	HeapString s("hello", &heap);
	VHAL_CHECK_EQ(s.Length(), static_cast<std::size_t>(5));
	VHAL_CHECK_EQ(s.Append(" world"), ResultStatus::ok);
	VHAL_CHECK_EQ(s.ToView(), std::string_view("hello world"));
	VHAL_CHECK_EQ(s.Find("world"), static_cast<std::size_t>(6));
	HeapString head(&heap);
	VHAL_CHECK_EQ(s.Substr(0, head, 5), ResultStatus::ok);
	VHAL_CHECK_EQ(head.ToView(), std::string_view("hello"));
	VHAL_CHECK(s.StartsWith("hell"));
	VHAL_CHECK(s.EndsWith("world"));
	VHAL_CHECK_EQ(s.Insert(0, ">> "), ResultStatus::ok);
	VHAL_CHECK_EQ(s.ToView(), std::string_view(">> hello world"));
}


void StringEraseWithNposCountRemovesToEnd() {
	MallocAllocator heap;
	HeapString s("abcdef", &heap);
	s.Erase(1, HeapString::Npos);
	VHAL_CHECK_EQ(s.Length(), static_cast<std::size_t>(1));
	VHAL_CHECK_EQ(s.ToView(), std::string_view("a"));
}


void StringSubstrCountOverflowIsClamped() {
	MallocAllocator heap;
	HeapString s("abcdef", &heap);
	HeapString part(&heap);
	VHAL_CHECK_EQ(s.Substr(2, part, HeapString::Npos - 1), ResultStatus::ok);
	VHAL_CHECK_EQ(part.ToView(), std::string_view("cdef"));
}


void StringAppendOfItself() {
	MallocAllocator heap;
	HeapString s("abcdefg", &heap);
	VHAL_CHECK_EQ(s.Append(s), ResultStatus::ok);
	VHAL_CHECK_EQ(s.ToView(), std::string_view("abcdefgabcdefg"));
}


void StringAppendStringFailureKeepsContent() {
	std::uint8_t buffer[4096];
	Memory::Heap<> heap(buffer, sizeof(buffer));
	Memory::AllocatorOf<Memory::Heap<>> inner(heap);
	RefusingAllocator alloc(inner);
	HeapString s("abc", &alloc);

	alloc.refusing = true;
	s.Append("defgh");

	VHAL_CHECK(TextIs(s, "abc"));
}


void StringAppendCharFailureKeepsContent() {
	std::uint8_t buffer[4096];
	Memory::Heap<> heap(buffer, sizeof(buffer));
	Memory::AllocatorOf<Memory::Heap<>> inner(heap);
	RefusingAllocator alloc(inner);
	HeapString s("abc", &alloc);

	alloc.refusing = true;
	s.Append('d');

	VHAL_CHECK(TextIs(s, "abc"));
}


void StringInsertFailureMidwayKeepsContent() {
	std::uint8_t buffer[4096];
	Memory::Heap<> heap(buffer, sizeof(buffer));
	Memory::AllocatorOf<Memory::Heap<>> inner(heap);
	RefusingAllocator alloc(inner);
	HeapString s("ab", &alloc);
	s.Append("cd");

	alloc.refusing = true;
	s.Insert(0, "xyzw");

	VHAL_CHECK(TextIs(s, "abcd"));
}


void StringInsertCharFailureKeepsContent() {
	std::uint8_t buffer[4096];
	Memory::Heap<> heap(buffer, sizeof(buffer));
	Memory::AllocatorOf<Memory::Heap<>> inner(heap);
	RefusingAllocator alloc(inner);
	HeapString s("abc", &alloc);

	alloc.refusing = true;
	s.Insert(1, 'x');

	VHAL_CHECK(TextIs(s, "abc"));
}


void StringConstructFailureYieldsEmpty() {
	std::uint8_t buffer[4096];
	Memory::Heap<> heap(buffer, sizeof(buffer));
	Memory::AllocatorOf<Memory::Heap<>> inner(heap);
	RefusingAllocator alloc(inner);

	alloc.refusing = true;
	HeapString s("abcdef", &alloc);

	VHAL_CHECK(TextIs(s, ""));
}


void StringCopyAssignFailureKeepsOldContent() {
	std::uint8_t buffer[4096];
	Memory::Heap<> heap(buffer, sizeof(buffer));
	Memory::AllocatorOf<Memory::Heap<>> inner(heap);
	RefusingAllocator alloc(inner);
	HeapString source("source text", &alloc);
	HeapString target("xy", &alloc);

	alloc.refusing = true;
	target = source;

	VHAL_CHECK(TextIs(target, "xy"));
}


void StringCheckedOperationsReportFailureAndKeepText() {
	std::uint8_t buffer[4096];
	Memory::Heap<> heap(buffer, sizeof(buffer));
	Memory::AllocatorOf<Memory::Heap<>> inner(heap);
	RefusingAllocator alloc(inner);

	// Full buffers (capacity 4 holding "abc"): every growing operation needs an allocation.
	HeapString appendChar("abc", &alloc);
	alloc.refusing = true;
	VHAL_CHECK_EQ(appendChar.Append('d'), ResultStatus::outOfMemory);
	alloc.refusing = false;
	VHAL_CHECK(TextIs(appendChar, "abc"));

	HeapString appendText("abc", &alloc);
	alloc.refusing = true;
	VHAL_CHECK_EQ(appendText.Append("d"), ResultStatus::outOfMemory);
	alloc.refusing = false;
	VHAL_CHECK(TextIs(appendText, "abc"));

	HeapString appendSelf("abc", &alloc);
	alloc.refusing = true;
	VHAL_CHECK_EQ(appendSelf.Append(appendSelf), ResultStatus::outOfMemory);
	alloc.refusing = false;
	VHAL_CHECK(TextIs(appendSelf, "abc"));

	HeapString insertChar("abc", &alloc);
	alloc.refusing = true;
	VHAL_CHECK_EQ(insertChar.Insert(1, 'x'), ResultStatus::outOfMemory);
	alloc.refusing = false;
	VHAL_CHECK(TextIs(insertChar, "abc"));

	HeapString insertText("abc", &alloc);
	alloc.refusing = true;
	VHAL_CHECK_EQ(insertText.Insert(0, "x"), ResultStatus::outOfMemory);
	alloc.refusing = false;
	VHAL_CHECK(TextIs(insertText, "abc"));

	HeapString source("source", &alloc);
	HeapString assignTarget("xy", &alloc);
	alloc.refusing = true;
	VHAL_CHECK_EQ(assignTarget.Assign(source), ResultStatus::outOfMemory);
	alloc.refusing = false;
	VHAL_CHECK(TextIs(assignTarget, "xy"));
	VHAL_CHECK(TextIs(source, "source"));
}


void StringIndexPastEndReportsOutOfRange() {
	std::uint8_t buffer[4096];
	Memory::Heap<> heap(buffer, sizeof(buffer));
	Memory::AllocatorOf<Memory::Heap<>> inner(heap);
	RefusingAllocator alloc(inner);
	HeapString s("ab", &alloc);
	VHAL_CHECK_EQ(s.Insert(2, 'x'), ResultStatus::ok);
	VHAL_CHECK_EQ(s.Insert(10, 'y'), ResultStatus::outOfRange);
	VHAL_CHECK_EQ(s.Insert(10, "y"), ResultStatus::outOfRange);
	VHAL_CHECK(TextIs(s, "abx"));
}


// A refused substring leaves the output and the source unchanged.
void StringSubstrFailureKeepsOutUnchanged() {
	std::uint8_t buffer[4096];
	Memory::Heap<> heap(buffer, sizeof(buffer));
	Memory::AllocatorOf<Memory::Heap<>> inner(heap);
	RefusingAllocator alloc(inner);
	HeapString s("abcdef", &alloc);
	HeapString out("xyz", &alloc);

	alloc.refusing = true;
	VHAL_CHECK(s.Substr(1, out, 3) != ResultStatus::ok);
	VHAL_CHECK(TextIs(out, "xyz"));
	VHAL_CHECK(TextIs(s, "abcdef"));
}


void StringInsertOwnSubrangeOnSuccess() {
	std::uint8_t buffer[4096];
	Memory::Heap<> heap(buffer, sizeof(buffer));
	Memory::AllocatorOf<Memory::Heap<>> inner(heap);
	RefusingAllocator alloc(inner);
	HeapString s("ab", &alloc);
	VHAL_CHECK_EQ(s.Append("cd"), ResultStatus::ok);

	// The source lies inside the buffer that the insertion rewrites.
	VHAL_CHECK_EQ(s.Insert(0, s.Data() + 2), ResultStatus::ok);
	VHAL_CHECK(TextIs(s, "cdabcd"));
}


int main() {
	StringBasicOperations();
	StringEraseWithNposCountRemovesToEnd();
	StringSubstrCountOverflowIsClamped();
	StringAppendOfItself();
	StringAppendStringFailureKeepsContent();
	StringAppendCharFailureKeepsContent();
	StringInsertFailureMidwayKeepsContent();
	StringInsertCharFailureKeepsContent();
	StringConstructFailureYieldsEmpty();
	StringCopyAssignFailureKeepsOldContent();
	StringCheckedOperationsReportFailureAndKeepText();
	StringIndexPastEndReportsOutOfRange();
	StringSubstrFailureKeepsOutUnchanged();
	StringInsertOwnSubrangeOnSuccess();

	return VhalCheck::Finish("TestStringEdit");
}
