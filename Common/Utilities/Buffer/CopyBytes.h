#pragma once
#include <cstddef>
#include <cstring>


// Copies count bytes from from to to, as memcpy does, for ranges that do not overlap. A zero count copies nothing and may come with
// a null pointer, which memcpy does not allow, so every copy of a span whose length is known at run time goes through this function.
inline void CopyBytes(void* to, const void* from, std::size_t count) {
	if (count != 0) {
		std::memcpy(to, from, count);
	}
}
