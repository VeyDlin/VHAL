// expect: the callable is larger than the Function's capacity
#include <Utilities/Callback/Function.h>
#include <array>
#include <cstdint>

void Build() {
	std::array<std::uint64_t, 4> payload{};
	Callback::Function<std::uint64_t()> tooLarge = [payload]() {
		return payload[0];
	};
	(void)tooLarge;
}
