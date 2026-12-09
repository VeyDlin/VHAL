#pragma once
#include <bit>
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
// words to a step and then one by one, then the bytes that are left. When the two ends differ in alignment, on a little-endian target,
// the bytes up to the first destination word that the source can build from aligned loads are copied one by one. Each later destination
// word is built from two aligned source words, shifted and or-ed together, so the copy still moves whole words. No load starts before
// from or ends after from + count: a word is built only when both of its aligned loads lie inside the range, and the bytes that are left
// are copied one by one, because a sanitizer reports a load that partly leaves the range even when the extra bytes are not used. On a
// big-endian target every byte is copied one by one, because the shift assumes the low address holds the low byte of a word. A word is
// loaded and stored with __builtin_memcpy of 4 bytes, which the compiler makes one load and one store, so the copy does not depend on
// the type of the buffers. The word copy is little-endian-neutral, since it moves the bytes as they are.


// Copies the 4 bytes at from to to as one word. The word is loaded and stored whole, so the compiler emits one load and one store.
inline void CopyBytesWord(unsigned char* to, const unsigned char* from) {
	std::uint32_t word = 0U;
	__builtin_memcpy(&word, from, sizeof(word));
	__builtin_memcpy(to, &word, sizeof(word));
}


// Builds the 4 bytes at to from the source at alignedFrom, which is 4-aligned, and the 4 bytes after it, shifted by shift bytes (1 to 3).
// The first word is shifted down and the second is shifted up, which is the byte order of a little-endian word, so the bytes that are
// used are the ones at alignedFrom + shift up to alignedFrom + shift + 3. Both loads are whole words, so they stay inside the source range
// when the caller has checked that alignedFrom + 8 is at most the end of the range.
inline void CopyBytesMergedWord(unsigned char* to, const unsigned char* alignedFrom, std::size_t shift) {
	std::uint32_t low = 0U;
	std::uint32_t high = 0U;
	__builtin_memcpy(&low, alignedFrom, sizeof(low));
	__builtin_memcpy(&high, alignedFrom + sizeof(low), sizeof(high));
	const std::uint32_t word = (low >> (8U * shift)) | (high << (32U - 8U * shift));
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
	} else if constexpr (std::endian::native == std::endian::little) {
		// Index i is the same byte at both ends. The source's aligned words start firstAlignedSource bytes in, and the aligned load for
		// index i starts shift bytes before it. So the first index whose loads both start at or after firstAlignedSource is
		// firstAlignedSource + shift. That index is 4-aligned at the destination too, because the two offsets add up to the destination's
		// distance to a 4-byte boundary, and every later word is 4 bytes further on.
		const std::size_t firstAlignedSource = static_cast<std::size_t>((4U - (fromAddress & 3U)) & 3U);
		const std::size_t shift = static_cast<std::size_t>((fromAddress - toAddress) & 3U);

		std::size_t start = firstAlignedSource + shift;
		if (start > count) {
			start = count;
		}

		for (; index < start; index++) {
			destination[index] = source[index];
		}

		// The second aligned load ends at index - shift + 8, which must not pass the end of the range, so a word is built only while
		// index + 8 - shift is at most count. The bytes after the last word are copied below.
		for (; index + 8U - shift <= count; index += 4U) {
			CopyBytesMergedWord(destination + index, source + index - shift, shift);
		}
	}

	for (; index < count; index++) {
		destination[index] = source[index];
	}
}
