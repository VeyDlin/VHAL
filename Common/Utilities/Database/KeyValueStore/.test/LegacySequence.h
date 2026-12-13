#pragma once
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>
#include <vector>


// The write sequence of the legacy image: a store of 24-byte payloads on two units of 256 bytes, with a write unit of 8 and the
// once rewrite rule. It writes single records, a group, removes and enough overwrites to compact, so the image holds a complete unit
// with its live records and an older unit behind it. The same sequence is run by the generator on the code before the key width
// parameter, and by the test on the code after it.
namespace LegacySequence {


constexpr uint32 MaxPayloadBytes = 24;
constexpr uint32 KeyCount = 6;


inline std::vector<uint8> Payload(uint32 seed, uint32 length) {
	std::vector<uint8> bytes(length);
	for (uint32 index = 0; index < length; index++) {
		bytes[index] = static_cast<uint8>((seed * 37 + index * 11) | 1);
	}

	return bytes;
}


template<typename StoreType>
void Run(StoreType& store) {
	std::vector<uint8> alpha = Payload(1, 5);
	std::vector<uint8> bravo = Payload(2, 9);
	store.Write(1, std::span<const uint8>(alpha));
	store.Write(2, std::span<const uint8>(bravo));

	std::vector<std::vector<uint8>> group = {Payload(3, 3), Payload(4, 7), Payload(5, 12)};
	auto source = [&group](uint32 index) -> typename StoreType::GroupItem {
		typename StoreType::GroupItem item;
		item.key = static_cast<uint16>(3 + index);
		item.payload = std::span<const uint8>(group[index]);
		return item;
	};
	store.WriteGroup(3, source);

	store.Remove(2);

	for (uint32 index = 0; index < 30; index++) {
		std::vector<uint8> value = Payload(10 + index, 5 + index % 17);
		store.Write(static_cast<uint16>(1 + index % 4), std::span<const uint8>(value));
	}

	std::vector<std::vector<uint8>> pair = {Payload(50, 4), Payload(51, 6)};
	auto pairSource = [&pair](uint32 index) -> typename StoreType::GroupItem {
		typename StoreType::GroupItem item;
		item.key = static_cast<uint16>(5 + index);
		item.payload = std::span<const uint8>(pair[index]);
		return item;
	};
	store.WriteGroup(2, pairSource);

	store.Remove(4);
}


} // namespace LegacySequence
