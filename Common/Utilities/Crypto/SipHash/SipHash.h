#pragma once
// SipHash-2-4 with a 64-bit result: the keyed hash of Aumasson and Bernstein. The constants, the round and the finalisation are those of
// siphash.c in the reference repository https://github.com/veorq/SipHash (public domain). The key is 16 bytes, read as two little-endian
// words, and the result is the 64-bit word, which the reference writes least significant byte first.
//
// It is a keyed pseudo-random function for short inputs, and it is meant for values that an attacker must not predict without the key,
// such as the initial sequence numbers and the ports of TCP. It is not a message digest and not a signature: without the key there is no
// collision resistance to rely on, and the result does not authenticate the data.
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <span>


class SipHash {
private:
	struct State {
		uint64 v0;
		uint64 v1;
		uint64 v2;
		uint64 v3;
	};


public:
	// The hash of data under key. The same key and data always give the same result, and the result depends on every byte of the data
	// and on every bit of the key.
	static uint64 Hash(std::span<const uint8, 16> key, std::span<const uint8> data) {
		uint64 key0 = ReadWord(key.data());
		uint64 key1 = ReadWord(key.data() + 8);
		State state{
			key0 ^ 0x736F6D6570736575ULL,
			key1 ^ 0x646F72616E646F6DULL,
			key0 ^ 0x6C7967656E657261ULL,
			key1 ^ 0x7465646279746573ULL
		};

		std::size_t wordCount = data.size() / 8;
		for (std::size_t index = 0; index < wordCount; index++) {
			uint64 message = ReadWord(data.data() + index * 8);
			state.v3 ^= message;
			Compress(state, 2);
			state.v0 ^= message;
		}

		uint64 last = static_cast<uint64>(data.size()) << 56U;
		std::size_t tailStart = wordCount * 8;
		for (std::size_t index = 0; index < data.size() - tailStart; index++) {
			last |= static_cast<uint64>(data[tailStart + index]) << (8U * index);
		}

		state.v3 ^= last;
		Compress(state, 2);
		state.v0 ^= last;

		state.v2 ^= 0xFFULL;
		Compress(state, 4);

		return state.v0 ^ state.v1 ^ state.v2 ^ state.v3;
	}


private:
	static constexpr uint64 Rotate(uint64 value, uint32 bits) {
		return (value << bits) | (value >> (64U - bits));
	}


	// The eight little-endian bytes at bytes, as one word.
	static uint64 ReadWord(const uint8* bytes) {
		uint64 word = 0;
		for (std::size_t index = 0; index < 8; index++) {
			word |= static_cast<uint64>(bytes[index]) << (8U * index);
		}

		return word;
	}


	// The SipRound of siphash.c, repeated rounds times.
	static void Compress(State& state, uint32 rounds) {
		for (uint32 round = 0; round < rounds; round++) {
			state.v0 += state.v1;
			state.v1 = Rotate(state.v1, 13);
			state.v1 ^= state.v0;
			state.v0 = Rotate(state.v0, 32);
			state.v2 += state.v3;
			state.v3 = Rotate(state.v3, 16);
			state.v3 ^= state.v2;
			state.v0 += state.v3;
			state.v3 = Rotate(state.v3, 21);
			state.v3 ^= state.v0;
			state.v2 += state.v1;
			state.v1 = Rotate(state.v1, 17);
			state.v1 ^= state.v2;
			state.v2 = Rotate(state.v2, 32);
		}
	}
};
