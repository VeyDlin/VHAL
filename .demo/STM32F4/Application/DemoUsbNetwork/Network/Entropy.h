#pragma once
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <array>
#include <cstddef>


namespace DemoUsbNetwork {
	// The random words of the TCP module for the demo. The F411 has no random number generator, so the seed is taken from the low bits of
	// ADC reads of the temperature sensor and of VREFINT, the unique ID, the cycle counter and the SysTick value. It is hashed with SipHash-2-4
	// into a key, and the words come from the same hash in counter mode. The seed is read on the first call, not at start-up, since the TCP
	// module asks only at its first connection.
	//
	// This is weaker than a hardware generator: the noise of an ADC read is a few low bits, the unique ID is not secret, and a device that can
	// read the memory or the ADC sees the seed. The demo page says so.
	class Entropy {
	public:
		// Returns the next 32 random bits.
		static uint32 NextWord();
		// The number of samples of the seed that gave a result, out of 32. noInit until the seed is taken.
		static Result<uint32> GoodSamples();


	private:
		static constexpr std::size_t KeyBytes = 16U;
		static constexpr std::size_t PoolBytes = 64U;
		static constexpr uint32 AdcSamples = 32U;

		// The seed is taken on the first call only: seeded is set once the key is built.
		static bool seeded;
		static std::array<uint8, KeyBytes> key;
		static uint64 counter;
		static uint32 goodSamples;


	private:
		static void Seed();
	};
}
