#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>


// Copies count bytes from from to to, as memcpy does, for ranges that do not overlap. A zero count copies nothing and may come with
// a null pointer, which memcpy does not allow, so every copy of a span whose length is known at run time goes through this function.
// The buffers are distinct at every caller: the source is a span the caller holds (a received packet, a payload, a header), and the
// destination is a ring slot or a buffer of its own, so no copy has both ends in one buffer and the ranges never overlap. The copy is
// memcpy, not memmove, because that holds for every caller.
//
// When both ends have the same address modulo 4, the bytes up to the next 4-byte boundary are copied one by one, then the words, four
// words to a step and then one by one, then the bytes that are left. Otherwise every byte is copied one by one. A word is loaded and
// stored with __builtin_memcpy of 4 bytes, which the compiler makes one load and one store, so the copy does not depend on the type
// of the buffers. The word copy is little-endian-neutral, since it moves the bytes as they are.


// Copies the 4 bytes at from to to as one word. The word is loaded and stored whole, so the compiler emits one load and one store.
inline void CopyBytesWord(unsigned char* to, const unsigned char* from) {
	std::uint32_t word = 0U;
	__builtin_memcpy(&word, from, sizeof(word));
	__builtin_memcpy(to, &word, sizeof(word));
}


// The copy itself is CopyBytes, which is out of line: the compiler emits it once per image, and every CopyBytes site is one call.
// The loop must not be turned back into a memcpy call, or CopyBytes would call itself, so GCC keeps its loops as loops.
#if defined(__GNUC__) && !defined(__clang__)
[[gnu::noinline, gnu::optimize("no-tree-loop-distribute-patterns")]]
#else
[[gnu::noinline]]
#endif
inline void CopyBytes(void* to, const void* from, std::size_t count) {
	// A zero count copies nothing, and a null pointer with a zero count is allowed, so nothing is touched before this test.
	if (count == 0) {
		return;
	}

	unsigned char* destination = static_cast<unsigned char*>(to);
	const unsigned char* source = static_cast<const unsigned char*>(from);
	std::size_t index = 0;

	const std::uintptr_t toAddress = reinterpret_cast<std::uintptr_t>(to);
	const std::uintptr_t fromAddress = reinterpret_cast<std::uintptr_t>(from);
	if (((toAddress ^ fromAddress) & 3U) == 0U) {
		std::size_t head = static_cast<std::size_t>((4U - (toAddress & 3U)) & 3U);
		if (head > count) {
			head = count;
		}

		for (; index < head; index++) {
			destination[index] = source[index];
		}

		for (; count - index >= 16U; index += 16U) {
			CopyBytesWord(destination + index, source + index);
			CopyBytesWord(destination + index + 4U, source + index + 4U);
			CopyBytesWord(destination + index + 8U, source + index + 8U);
			CopyBytesWord(destination + index + 12U, source + index + 12U);
		}

		for (; count - index >= 4U; index += 4U) {
			CopyBytesWord(destination + index, source + index);
		}
	}

	for (; index < count; index++) {
		destination[index] = source[index];
	}
}
