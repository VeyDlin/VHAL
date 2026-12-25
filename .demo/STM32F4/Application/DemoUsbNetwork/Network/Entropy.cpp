#include <DemoUsbNetwork/Network/Entropy.h>
#include <Bsp.h>
#include <System/System.h>
#include <Utilities/Crypto/SipHash/SipHash.h>
#include <span>


namespace DemoUsbNetwork {
namespace {
	// The temperature sensor and VREFINT are on channels 16 and 17 of ADC1. These numbers are from the author's knowledge of the F4 and were not
	// checked against the reference manual in this build; the board check confirms them with a read that is not constant.
	constexpr uint32 AdcTemperatureChannel = 16U;
	constexpr uint32 AdcVrefintChannel = 17U;
	// The longest sample time (the field value 7). It is chosen for the temperature sensor's slow settling; the value was not checked against
	// the datasheet in this build.
	constexpr uint32 AdcLongestSampleTime = 7U;
	constexpr uint32 AdcWaitPasses = 100000U;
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


// The pool takes the low nibble of each Adc sample, two samples to a byte, then the unique ID, the cycle counter, the SysTick value and the
// millisecond count. Two hashes of the pool give the 16 bytes of the key.
void Entropy::Seed() {
	EnableAdc();

	std::array<uint8, 64> pool{};
	for (uint32 sample = 0U; sample < AdcSamples; sample++) {
		uint32 channel = (sample % 2U == 0U) ? AdcTemperatureChannel : AdcVrefintChannel;
		uint8 nibble = static_cast<uint8>(ReadAdc(channel) & 0x0FU);
		pool[sample / 2U] = static_cast<uint8>(pool[sample / 2U] | (nibble << (4U * (sample % 2U))));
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


// The ADC is set once: its clock divided by four (APB2 runs at 96 MHz, so this is 24 MHz; the limit of the ADC clock was not checked against the
// datasheet in this build), the temperature sensor and VREFINT switched on, and a long sample time for both channels. A conversion is started in software and polled, with a pass limit so a
// stopped Adc cannot hold the thread.
void Entropy::EnableAdc() {
	RCC->APB2ENR |= RCC_APB2ENR_ADC1EN;
	ADC1_COMMON->CCR |= ADC_CCR_TSVREFE | ADC_CCR_ADCPRE_0;
	ADC1->SMPR1 |= (AdcLongestSampleTime << 18U) | (AdcLongestSampleTime << 21U);
	ADC1->SQR1 = 0U;
	ADC1->CR2 |= ADC_CR2_ADON;
}


uint32 Entropy::ReadAdc(uint32 channel) {
	ADC1->SQR3 = channel;
	ADC1->CR2 |= ADC_CR2_SWSTART;

	uint32 passes = 0U;
	while (((ADC1->SR & ADC_SR_EOC) == 0U) && (passes < AdcWaitPasses)) {
		passes++;
	}

	return ADC1->DR;
}
}
