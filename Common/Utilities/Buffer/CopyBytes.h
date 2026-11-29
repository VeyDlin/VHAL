#pragma once
#include <cstddef>
#include <cstring>


// Copies count bytes from from to to, as memcpy does, for ranges that do not overlap. A zero count copies nothing and may come with
// a null pointer, which memcpy does not allow, so every copy of a span whose length is known at run time goes through this function.
// The buffers are distinct at every caller: the source is a span the caller holds (a received packet, a payload, a header), and the
// destination is a ring slot or a buffer of its own, so no copy has both ends in one buffer and the ranges never overlap. The copy is
// memcpy, not memmove, because that holds for every caller.
inline void CopyBytes(void* to, const void* from, std::size_t count) {
	if (count != 0) {
		std::memcpy(to, from, count);
	}
}
