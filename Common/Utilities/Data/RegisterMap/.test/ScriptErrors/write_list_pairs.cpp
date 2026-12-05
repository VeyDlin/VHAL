// expect: RegisterScript: a write list is at most 255 pairs
#include <Utilities/Data/RegisterMap/RegisterScript.h>
#include <array>


constexpr std::array<ScriptPair, 256> ManyPairs() {
	std::array<ScriptPair, 256> pairs{};
	for (std::size_t index = 0; index < pairs.size(); index++) {
		pairs[index] = ScriptPair{ static_cast<uint16>(index), 0x01 };
	}
	return pairs;
}

constexpr auto pairs = ManyPairs();

constexpr auto Wrong = RawScript<0x3C, 8, 8>()
	.Pairs(pairs)
	.Build();
