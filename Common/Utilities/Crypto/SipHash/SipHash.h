#pragma once
// SipHash-2-4 with a 64-bit result: the keyed hash of Aumasson and Bernstein. The constants, the round and the finalisation are those of
// siphash.c in the reference repository https://github.com/veorq/SipHash (public domain). The key is 16 bytes, read as two little-endian
// words, and the result is the 64-bit word, which the reference writes least significant byte first.
//
// It is a keyed pseudo-random function for short inputs, and it is meant for values that an attacker must not predict without the key,
// such as the initial sequence numbers and the ports of TCP. Being keyed, it can serve as a short authentication code. It is not a message
// digest and not a signature. Whoever knows the key can find two inputs with the same result, and the 64-bit result is short for a message
// authentication code: when a message must be authenticated, use HMAC (Utilities/Crypto/Hmac/Hmac.h).
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <span>


class SipHash {
private:
	struct State {
		uint64 firstLane;
		uint64 secondLane;
		uint64 thirdLane;
		uint64 fourthLane;
	};


public:
	// The hash of data under key. The same key and data always give the same result, and the result depends on every byte of the data
	// and on every bit of the key.
	static uint64 Hash(std::span<const uint8, 16> key, std::span<const uint8> data) {
		uint64 keyFirstWord = ReadWord(key.data());
		uint64 keySecondWord = ReadWord(key.data() + 8);
		State state{
			keyFirstWord ^ 0x736F6D6570736575ULL,
			keySecondWord ^ 0x646F72616E646F6DULL,
			keyFirstWord ^ 0x6C7967656E657261ULL,
			keySecondWord ^ 0x7465646279746573ULL
		};

		std::size_t wordCount = data.size() / 8;
		for (std::size_t index = 0; index < wordCount; index++) {
			uint64 message = ReadWord(data.data() + index * 8);
			state.fourthLane ^= message;
			Compress(state, 2);
			state.firstLane ^= message;
		}

		uint64 last = static_cast<uint64>(data.size()) << 56U;
		std::size_t tailStart = wordCount * 8;
		for (std::size_t index = 0; index < data.size() - tailStart; index++) {
			last |= static_cast<uint64>(data[tailStart + index]) << (8U * index);
		}

		state.fourthLane ^= last;
		Compress(state, 2);
		state.firstLane ^= last;

		state.thirdLane ^= 0xFFULL;
		Compress(state, 4);

		return state.firstLane ^ state.secondLane ^ state.thirdLane ^ state.fourthLane;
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
			state.firstLane += state.secondLane;
			state.secondLane = Rotate(state.secondLane, 13);
			state.secondLane ^= state.firstLane;
			state.firstLane = Rotate(state.firstLane, 32);
			state.thirdLane += state.fourthLane;
			state.fourthLane = Rotate(state.fourthLane, 16);
			state.fourthLane ^= state.thirdLane;
			state.firstLane += state.fourthLane;
			state.fourthLane = Rotate(state.fourthLane, 21);
			state.fourthLane ^= state.firstLane;
			state.thirdLane += state.secondLane;
			state.secondLane = Rotate(state.secondLane, 17);
			state.secondLane ^= state.thirdLane;
			state.thirdLane = Rotate(state.thirdLane, 32);
		}
	}
};
