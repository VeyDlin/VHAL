#include <VhalCheck.h>
#include <Utilities/Memory/String.h>

#include "AllocatorDoubles.h"
#include "SimCheck.h"

#include <array>
#include <cstddef>
#include <span>


// Host tests of the String storage policies. The same body runs over Inside, FromHeap and External: a write within the capacity
// succeeds, a write past a fixed capacity is refused with filled, and the text is unchanged by the refusal.


namespace {

template <typename Policy, bool Grows, typename Make>
void StringPolicyBody(Make make) {
	Memory::String<4, Policy> text = make();
	VHAL_CHECK(text.Ready());
	VHAL_CHECK(text.Empty());
	VHAL_CHECK_EQ(text.Length(), static_cast<std::size_t>(0));
	VHAL_CHECK(text.Data()[0] == '\0');
	VHAL_CHECK(text.At(0) == nullptr);

	VHAL_CHECK_EQ(text.Append("abcd"), ResultStatus::ok);
	VHAL_CHECK_EQ(text.Length(), static_cast<std::size_t>(4));
	VHAL_CHECK_EQ(text.ToView(), std::string_view("abcd"));
	VHAL_CHECK(text.At(0) != nullptr);
	VHAL_CHECK_EQ(*text.At(0), 'a');
	VHAL_CHECK(text.At(4) == nullptr);
	VHAL_CHECK(text.Data()[4] == '\0');

	VHAL_CHECK_EQ(text.Append('e'), Grows ? ResultStatus::ok : ResultStatus::filled);
	VHAL_CHECK_EQ(text.Length(), Grows ? static_cast<std::size_t>(5) : static_cast<std::size_t>(4));
	VHAL_CHECK_EQ(text.Insert(0, "xy"), Grows ? ResultStatus::ok : ResultStatus::filled);

	if constexpr (Grows) {
		VHAL_CHECK_EQ(text.ToView(), std::string_view("xyabcde"));
	} else {
		VHAL_CHECK_EQ(text.ToView(), std::string_view("abcd"));
	}

	text.Erase(0, 2);
	VHAL_CHECK_EQ(text.ToView(), Grows ? std::string_view("abcde") : std::string_view("cd"));
}

}


void StringInsideBody() {
	StringPolicyBody<Memory::Inside, false>([] {
		return Memory::String<4>();
	});
}


void StringFromHeapBody() {
	MallocAllocator allocator;
	StringPolicyBody<Memory::FromHeap<>, true>([&allocator] {
		return Memory::String<4, Memory::FromHeap<>>(&allocator);
	});
}


void StringExternalBody() {
	std::array<char, 5> memory = {};
	StringPolicyBody<Memory::External, false>([&memory] {
		return Memory::String<4, Memory::External>(std::span<char>(memory));
	});
}


// An External string is ready only when its span holds the Capacity characters and the terminator.
void StringExternalTooSmallRefuses() {
	std::array<char, 4> memory = {};
	Memory::String<4, Memory::External> text{std::span<char>(memory)};
	VHAL_CHECK(!text.Ready());
	VHAL_CHECK_EQ(text.Append("ab"), ResultStatus::notReady);
	VHAL_CHECK(text.Empty());
}


int main() {
	StringInsideBody();
	StringFromHeapBody();
	StringExternalBody();
	StringExternalTooSmallRefuses();

	return VhalCheck::Finish("TestStringStorage");
}
