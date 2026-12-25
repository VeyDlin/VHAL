#include <DemoUsbNetwork/Network/Entropy.h>
#include <Bsp.h>
#include <System/System.h>
#include <Utilities/Crypto/SipHash/SipHash.h>
#include <span>


namespace DemoUsbNetwork {
namespace {
	// The channels of the temperature sensor and of VREFINT, by their vendor names. On the F411 the sensor is channel 18 and VREFINT is
	// channel 17 (stm32f4xx_ll_adc.h, LL_ADC_CHANNEL_TEMPSENSOR and LL_ADC_CHANNEL_VREFINT). The adapter takes the decimal number.
	constexpr uint8 TemperatureChannel = static_cast<uint8>(__LL_ADC_CHANNEL_TO_DECIMAL_NB(LL_ADC_CHANNEL_TEMPSENSOR));
	constexpr uint8 VrefintChannel = static_cast<uint8>(__LL_ADC_CHANNEL_TO_DECIMAL_NB(LL_ADC_CHANNEL_VREFINT));
	// The sampling time that gives the longest sample time of the adapter, LL_ADC_SAMPLINGTIME_480CYCLES: the adapter takes the first entry of
	// its table that is not shorter than the request, and this value is above the table's 144-cycle entry.
	constexpr uint32 SampleTimeNs = 480000U;
	// Each read gets both channels, so one start of the sequence gives two samples.
	constexpr uint32 ResultsPerRead = 2U;
	// A conversion takes some microseconds, so a read that waits for ten milliseconds has lost its conversion.
	constexpr uint32 ReadTimeoutMs = 10U;
	// The fixed key of the hash. It only fixes the function: the entropy is the input, and the key does not need to be secret.
	constexpr std::array<uint8, 16> FixedKey = { 0x56, 0x48, 0x41, 0x4C, 0x20, 0x54, 0x43, 0x50, 0x2F, 0x49, 0x50, 0x20, 0x64, 0x65, 0x6D, 0x6F };
	constexpr std::size_t UniqueIdOffset = 16U;
	constexpr std::size_t CycleOffset = 28U;
	constexpr std::size_t SysTickOffset = 32U;
	constexpr std::size_t MillisecondOffset = 36U;


	void StoreWord(std::span<uint8> pool, std::size_t offset, uint32 value) {
		for (std::size_t index = 0U; index < 4U; index++) {
			pool[offset + index] = static_cast<uint8>(value >> (8U * index));
		}
	}
}


bool Entropy::seeded = false;
std::array<uint8, Entropy::KeyBytes> Entropy::key{};
uint64 Entropy::counter = 0U;
uint32 Entropy::goodSamples = 0U;


uint32 Entropy::NextWord() {
	if (!seeded) {
		Seed();
	}

	std::array<uint8, 8> block{};
	for (std::size_t index = 0U; index < block.size(); index++) {
		block[index] = static_cast<uint8>(counter >> (8U * index));
	}

	counter++;
	uint64 hash = SipHash::Hash(std::span<const uint8, KeyBytes>(key), block);
	return static_cast<uint32>(hash) ^ static_cast<uint32>(hash >> 32U);
}


Result<uint32> Entropy::GoodSamples() {
	if (!seeded) {
		return ResultStatus::noInit;
	}

	return Ok<uint32>(goodSamples);
}


// The pool takes the low nibble of each ADC sample, two samples to a byte, then the unique ID, the cycle counter, the SysTick value and the
// millisecond count. Two hashes of the pool give the 16 bytes of the key. A read that gives no result leaves its nibbles at zero and is not
// counted; the seed is taken all the same.
void Entropy::Seed() {
	std::array<uint8, PoolBytes> pool{};
	goodSamples = 0U;

	bool configured = Bsp::adcAdapter.SetParameters(AdcAdapterF4::Parameters()) == ResultStatus::ok;
	if (configured) {
		configured = Bsp::adcAdapter.ConfigRegularGroup(
			AdcAdapterF4::RegularParameters{ AdcAdapterF4::TriggerSource::Software },
			{
				{ TemperatureChannel, SampleTimeNs },
				{ VrefintChannel, SampleTimeNs }
			}
		) == ResultStatus::ok;
	}

	Bsp::adcAdapter.SetTimeout(ReadTimeoutMs);
	for (uint32 read = 0U; configured && read < AdcSamples / ResultsPerRead; read++) {
		std::array<uint16, ResultsPerRead> values{};
		if (Bsp::adcAdapter.ReadArray<uint16>(values.data(), ResultsPerRead) != ResultStatus::ok) {
			continue;
		}

		for (uint32 index = 0U; index < ResultsPerRead; index++) {
			uint32 sample = read * ResultsPerRead + index;
			uint8 nibble = static_cast<uint8>(values[index] & 0x0FU);
			pool[sample / 2U] = static_cast<uint8>(pool[sample / 2U] | (nibble << (4U * (sample % 2U))));
			goodSamples++;
		}
	}

	std::array<uint8, Bsp::UniqueIdSize> uniqueId{};
	Bsp::ReadUniqueId(uniqueId);
	for (std::size_t index = 0U; index < uniqueId.size(); index++) {
		pool[UniqueIdOffset + index] = uniqueId[index];
	}

	CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
	DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
	StoreWord(pool, CycleOffset, DWT->CYCCNT);
	StoreWord(pool, SysTickOffset, SysTick->VAL);
	StoreWord(pool, MillisecondOffset, static_cast<uint32>(System::GetMs()));
	StoreWord(pool, MillisecondOffset + 4U, static_cast<uint32>(System::GetMs() >> 32U));

	uint64 first = SipHash::Hash(std::span<const uint8, 16>(FixedKey), pool);
	pool[pool.size() - 1U] = static_cast<uint8>(pool[pool.size() - 1U] ^ 0x5AU);
	uint64 second = SipHash::Hash(std::span<const uint8, 16>(FixedKey), pool);
	for (std::size_t index = 0U; index < 8U; index++) {
		key[index] = static_cast<uint8>(first >> (8U * index));
		key[8U + index] = static_cast<uint8>(second >> (8U * index));
	}

	seeded = true;
}
}
