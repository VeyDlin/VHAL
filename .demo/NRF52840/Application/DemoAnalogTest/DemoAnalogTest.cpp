#include <DemoAnalogTest/DemoAnalogTest.h>
#include <Adapter/Port/Nordic/NRF52/AdcAdapterNRF52.h>
#include <Adapter/Port/Nordic/NRF52/CompAdapterNRF52.h>
#include <Adapter/Port/Nordic/NRF52/FlashAdapterNRF52.h>
#include <Adapter/Port/Nordic/NRF52/PowerAdapterNRF52.h>
#include <Adapter/Port/Nordic/NRF52/Helper/SaadcConversion.h>
#include <Drivers/Memory/RawFlash/InternalFlash.h>
#include <Protocols/Rtt/RttChannel.h>
#include <Utilities/Database/KeyValueStore/KeyValueStore.h>
#include <array>
#include <cstdint>
#include <span>


// The RTT console: channel 0, 1 KB up and 64 bytes down, as in DemoNor.
RttChannel<1024, 64> rtt;


namespace DemoAnalogTest {


using AAdc = class AdcAdapterNRF52;
using AComp = class CompAdapterNRF52;
using AFlash = class FlashAdapterNRF52;
using APower = class PowerAdapterNRF52;
using ResetCause = APower::ResetCause;


namespace {


// The pins, the flash pages and the limits of the self-test, in one place.
//
// The comparator probe is AIN1, which the test drives from P0.03 (port 0, pin 3). The local nRF sources give no AIN-to-pin table, so the
// lead confirms AIN1 = P0.03 on the board before the run. The pin is a GPIO output of this test with its input buffer disconnected, and
// the comparator reads it on AIN1; no wire is needed. P0.02, P0.13, P0.18, P0.09, P0.10, P1.11, P1.13, P1.15 and the USB pins are not used.
constexpr uint32 probePin = 3U;
//
// The NVMC test page, 4 KB at 0xEC000 (the lead confirms it is free before the run). The page is erased, written and read back. Nothing
// outside it is written, except the refusal probes, which must return invalidParameter without touching the flash.
constexpr uint32 testPageStart = 0xEC000U;
constexpr uint32 testPageEnd = 0xED000U;
constexpr uint32 testPageBytes = 4096U;
//
// The KeyValueStore pages, two 4 KB pages at 0xEA000 to 0xEBFFF (the lead confirms them before the run). protectedEnd is the start of the
// store, so the region check of InternalFlash accepts it and refuses anything below it.
constexpr uint32 storeStart = 0xEA000U;
constexpr uint32 storeSize = 0x2000U;
constexpr uint32 storeProtectedEnd = 0xEA000U;
//
// The address of the UICR. It is never written: the probe must be refused by the region check.
constexpr uint32 uicrAddress = 0x10001000U;
//
// SAADC: the VDD band is 3.0 to 3.5 V. The basis: the board runs from the 3.3 V regulator output (REGOUT0 at its 3.3 V setting, nRF52840
// PS power section), and 3.0 to 3.5 V is the band a 3.3 V rail keeps with a battery-less supply margin. The lead may tighten it on the bench.
constexpr uint32 vddBandLowMv = 3000U;
constexpr uint32 vddBandHighMv = 3500U;
constexpr uint32 adcSamplingTimeNs = 10000U;
constexpr uint32 adcReferenceMv = 600U;
constexpr uint32 oversampleReadCount = 256U;
//
// SAADC: VDDH. In the high-voltage mode, VDD comes from VDDH through the REG0 regulator, so VDDH is at or above VDD; on USB it is near
// the 5 V bus. The top of the band is 5.5 V, the VDDH maximum in Nordic's nRF52833 recommended operating conditions
// (https://infocenter.nordicsemi.com/topic/ps_nrf52833/recommended_op_conditions.html); the nRF52840 table was not checked.
constexpr uint32 vddhBandHighMv = 5500U;
//
// SAADC: the 256x oversampled read takes 256 conversions, so it must take at least 100 times as long as one bypass read. The mean of
// 256 reads must be within 4 codes of the bypass mean: both read the same supply.
constexpr uint32 oversampleMinimumTimeRatio = 100U;
constexpr uint32 oversampleCodeTolerance = 4U;
//
// POWER: the sleep is 100 ms, and the check accepts up to 110 ms (the tick is 1 ms, so the wake granularity is 1 ms).
constexpr uint32 sleepMs = 100U;
constexpr uint32 sleepToleranceMs = 10U;
//
// KeyValueStore: the payload bound of the store.
constexpr uint32 storePayloadBytes = 256U;
constexpr uint16 storeKey = 7U;


uint32 passCount = 0U;
uint32 failCount = 0U;

AAdc adc;
AComp comp;
AFlash flash;
APower power;
InternalFlash<AFlash> part;
KeyValueStore<storePayloadBytes> store;
KeyValueStore<storePayloadBytes> remounted;


Console& Out() {
	return System::console;
}


// Writes one PASS or FAIL line and counts it.
void Report(const char* name, bool pass) {
	if (pass) {
		passCount++;
		Out() << "PASS " << name << Console::endl;
	} else {
		failCount++;
		Out() << "FAIL " << name << Console::endl;
	}
}


const char* ResetCauseName(ResetCause cause) {
	switch (cause) {
		case ResetCause::PowerOn: return "power-on";
		case ResetCause::Pin: return "pin";
		case ResetCause::Software: return "software";
		case ResetCause::IndependentWatchdog: return "watchdog";
		case ResetCause::LowPowerWakeup: return "low-power wakeup";
		case ResetCause::Unknown: return "unknown";
		default: return "other";
	}
}


// POWER: the reset reason is decoded and cleared, then the sleep is timed on the DWT cycle counter.
void RunPowerTests() {
	Report("power setparameters", power.SetParameters(APower::Parameters{}) == ResultStatus::ok);

	Out() << "RESETREAS 0x" << Print::Format::Hex << NRF_POWER->RESETREAS << Print::Format::Dec << " cause " << ResetCauseName(power.GetResetCause()) << Console::endl;

	power.ClearResetCause();
	Report("power reset reason cleared", NRF_POWER->RESETREAS == 0U);

	// The DWT cycle counter times the sleep. The sleep is a WFE loop: the 1 ms tick interrupt wakes the core, and the loop ends when
	// the counted cycles reach 100 ms.
	CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
	DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
	const uint32 cyclesPerMs = SystemCoreClock / 1000U;
	const uint32 targetCycles = cyclesPerMs * sleepMs;
	const uint32 startCycles = DWT->CYCCNT;
	while ((DWT->CYCCNT - startCycles) < targetCycles) {
		__WFE();
	}

	const uint32 elapsedCycles = DWT->CYCCNT - startCycles;
	const uint32 elapsedMs = elapsedCycles / cyclesPerMs;
	Out() << "sleep " << elapsedMs << " ms" << Console::endl;
	Report("power sleep 100 ms with WFE", elapsedMs >= sleepMs && elapsedMs <= sleepMs + sleepToleranceMs);
}


// SAADC: configures one channel at rank 1 with the given settings, and reads one sample into code.
ResultStatus ConfigureAndRead(uint8 channel, AAdc::ChannelSettings settings, uint16& code) {
	ResultStatus status = adc.SetChannelSettings(1U, settings);
	if (status != ResultStatus::ok) {
		return status;
	}

	AAdc::RegularParameters regular;
	status = adc.ConfigRegularGroup(regular, { AAdc::RegularChannel{ channel, adcSamplingTimeNs } });
	if (status != ResultStatus::ok) {
		return status;
	}

	return adc.ReadArray(&code, 1U);
}


// SAADC: reads oversampleReadCount samples of the configured channel, and returns the spread between the largest and smallest code, and
// their mean.
ResultStatus MeasureSpread(uint32& spread, uint32& mean) {
	uint16 minimum = 0xFFFFU;
	uint16 maximum = 0U;
	uint32 sum = 0U;
	for (uint32 index = 0U; index < oversampleReadCount; index++) {
		uint16 code = 0U;
		ResultStatus status = adc.ReadArray(&code, 1U);
		if (status != ResultStatus::ok) {
			return status;
		}

		sum += code;
		if (code < minimum) {
			minimum = code;
		}

		if (code > maximum) {
			maximum = code;
		}
	}

	spread = static_cast<uint32>(maximum - minimum);
	mean = (sum + oversampleReadCount / 2U) / oversampleReadCount;
	return ResultStatus::ok;
}


// SAADC: one read of the configured channel, timed on the DWT cycle counter.
ResultStatus TimedRead(uint16& code, uint32& cycles) {
	const uint32 startCycles = DWT->CYCCNT;
	ResultStatus status = adc.ReadArray(&code, 1U);
	cycles = DWT->CYCCNT - startCycles;
	return status;
}


// SAADC: VDD and VDDHDIV5 at 12 bits with the 1/6 gain, which spans 0 to 3.6 V of the input. VDDHDIV5 is VDDH divided by five, so its
// millivolts are multiplied by five. Then the oversampling: the 256x read must take the time of its 256 conversions and give the bypass
// code. The spread over 256 reads is printed and must not grow; on a quiet supply both spreads can be 0.
void RunAdcTests() {
	Report("adc setparameters", adc.SetParameters(AAdc::Parameters{}) == ResultStatus::ok);
	Report("adc calibration", adc.Calibration() == ResultStatus::ok);

	const AAdc::ChannelSettings sixthGain{ AAdc::Gain::Sixth, AAdc::Reference::Internal, AAdc::noNegativeInput };
	const SaadcConversion::GainFraction sixthFraction = AAdc::GainOf(AAdc::Gain::Sixth);

	uint16 vddCode = 0U;
	ResultStatus status = ConfigureAndRead(8U, sixthGain, vddCode);
	Report("adc read VDD", status == ResultStatus::ok);
	const uint32 vddMv = SaadcConversion::MillivoltsFromCode(static_cast<int32>(vddCode), 12U, sixthFraction, adcReferenceMv);
	Out() << "VDD " << vddMv << " mV" << Console::endl;
	Report("adc VDD in 3.0 to 3.5 V", vddMv >= vddBandLowMv && vddMv <= vddBandHighMv);

	uint16 dividerCode = 0U;
	status = ConfigureAndRead(9U, sixthGain, dividerCode);
	Report("adc read VDDHDIV5", status == ResultStatus::ok);
	const uint32 dividerMv = SaadcConversion::MillivoltsFromCode(static_cast<int32>(dividerCode), 12U, sixthFraction, adcReferenceMv) * 5U;
	Out() << "VDDHDIV5 x5 " << dividerMv << " mV" << Console::endl;
	Report("adc VDDH at or above VDD and at most 5.5 V", dividerMv + oversampleCodeTolerance * 5U >= vddMv && dividerMv <= vddhBandHighMv);

	// Without oversampling, then with 256x oversampling. The setting takes effect at the next configuration.
	uint32 bypassSpread = 0U;
	uint32 oversampledSpread = 0U;
	uint32 bypassMean = 0U;
	uint32 oversampledMean = 0U;
	uint16 bypassCode = 0U;
	uint16 oversampledCode = 0U;
	uint32 bypassCycles = 0U;
	uint32 oversampledCycles = 0U;
	adc.SetOversample(AAdc::Oversample::Bypass);
	status = ConfigureAndRead(8U, sixthGain, vddCode);
	if (status == ResultStatus::ok) {
		status = TimedRead(bypassCode, bypassCycles);
	}

	if (status == ResultStatus::ok) {
		status = MeasureSpread(bypassSpread, bypassMean);
	}

	Report("adc bypass reads", status == ResultStatus::ok);

	adc.SetOversample(AAdc::Oversample::Times256);
	status = ConfigureAndRead(8U, sixthGain, vddCode);
	if (status == ResultStatus::ok) {
		status = TimedRead(oversampledCode, oversampledCycles);
	}

	if (status == ResultStatus::ok) {
		status = MeasureSpread(oversampledSpread, oversampledMean);
	}

	Report("adc 256x reads", status == ResultStatus::ok);
	Out() << "bypass: one read " << bypassCode << " in " << bypassCycles << " cycles, mean " << bypassMean << ", spread " << bypassSpread
		<< "; 256x: one read " << oversampledCode << " in " << oversampledCycles << " cycles, mean " << oversampledMean << ", spread "
		<< oversampledSpread << Console::endl;
	Report("adc 256x read takes its 256 conversions", oversampledCycles >= bypassCycles * oversampleMinimumTimeRatio);
	const uint32 meanDistance = oversampledMean > bypassMean ? oversampledMean - bypassMean : bypassMean - oversampledMean;
	Report("adc 256x mean matches the bypass mean", meanDistance <= oversampleCodeTolerance);
	Report("adc 256x spread not above the bypass spread", oversampledSpread <= bypassSpread);

	adc.Deinitialization();
}


// COMP: the probe pin as an input with its pull resistor down or up, and the input buffer disconnected.
void PullProbe(bool high) {
	const uint32 pull = high ? GPIO_PIN_CNF_PULL_Pullup : GPIO_PIN_CNF_PULL_Pulldown;
	NRF_P0->PIN_CNF[probePin] = (GPIO_PIN_CNF_DIR_Input << GPIO_PIN_CNF_DIR_Pos) | (GPIO_PIN_CNF_INPUT_Disconnect << GPIO_PIN_CNF_INPUT_Pos) |
		(pull << GPIO_PIN_CNF_PULL_Pos);
}


// COMP: the comparator compares AIN1 with the internal 1.2 V reference. Nothing is wired: the probe pin is pulled down, then up, by its
// own pull resistor. A GPIO output does not reach the comparator: while the COMP selects the pin, the pin read 0 with its output set to 1
// on the board, and with the COMP off the same pin followed its pull resistor.
void RunCompTests() {
	PullProbe(false);

	AComp::Parameters parameters;
	parameters.inputPlus = AComp::inputPlusAin1;
	parameters.inputMinus = AComp::inputMinusInt1V2;
	parameters.inputHysteresis = AComp::hysteresisNone;
	parameters.outputBlankingSource = AComp::OutputBlankingSourceOption{ 0U };
	Report("comp setparameters", comp.SetParameters(parameters) == ResultStatus::ok);

	PullProbe(false);
	System::DelayMs(1U);
	const bool levelWhenLow = comp.GetOutputLevel();

	PullProbe(true);
	System::DelayMs(1U);
	const bool levelWhenHigh = comp.GetOutputLevel();

	Report("comp output low with the pin at 0 V", !levelWhenLow);
	Report("comp output high with the pin at VDD", levelWhenHigh);

	comp.Deinitialization();
	NRF_P0->PIN_CNF[probePin] = 0U;
}


// NVMC: the test page is erased, written with a pattern, read back, rewritten over zero bits, and the out-of-region probes are refused.
void RunNvmcTests() {
	AFlash::Parameters parameters;
	parameters.startAddress = testPageStart;
	parameters.endAddress = testPageEnd;
	Report("nvmc setparameters", flash.SetParameters(parameters) == ResultStatus::ok);

	const uint32 sector = flash.GetSectorNumber(testPageStart);
	Report("nvmc erase test page", flash.SectorErase(sector) == ResultStatus::ok);

	volatile uint32* words = reinterpret_cast<volatile uint32*>(static_cast<uintptr_t>(testPageStart));
	const uint32 wordCount = testPageBytes / 4U;

	bool erased = true;
	for (uint32 index = 0U; index < wordCount; index++) {
		if (words[index] != 0xFFFFFFFFU) {
			erased = false;
		}
	}

	Report("nvmc page erased to 0xFF", erased);

	std::array<uint32, 16> pattern{};
	for (uint32 index = 0U; index < pattern.size(); index++) {
		pattern[index] = 0xA5C30000U + index;
	}

	Report("nvmc write pattern", flash.WriteData(reinterpret_cast<uint32*>(static_cast<uintptr_t>(testPageStart)), pattern.data(), pattern.size() * 4U) == ResultStatus::ok);

	bool readBack = true;
	for (uint32 index = 0U; index < pattern.size(); index++) {
		if (words[index] != pattern[index]) {
			readBack = false;
		}
	}

	Report("nvmc read back pattern", readBack);

	// Rewrite rule: a word written over bits at 0 keeps those bits at 0. 0x0F0F0F0F written, then 0xFFFFFFFF written over it, reads 0x0F0F0F0F.
	const uint32 rewriteOffset = 0x100U;
	const uint32 firstWord = 0x0F0F0F0FU;
	const uint32 secondWord = 0xFFFFFFFFU;
	const uint32 rewriteAddress = testPageStart + rewriteOffset;
	flash.WriteData(reinterpret_cast<uint32*>(static_cast<uintptr_t>(rewriteAddress)), &firstWord, 4U);
	flash.WriteData(reinterpret_cast<uint32*>(static_cast<uintptr_t>(rewriteAddress)), &secondWord, 4U);
	Report("nvmc rewrite keeps zero bits", words[rewriteOffset / 4U] == 0x0F0F0F0FU);

	// Refusals: the store's page, the UICR and the page after the test page. Each must return invalidParameter, and none may touch the flash.
	const uint32 probeValue = 0x12345678U;
	const uint32 storeAddress = storeStart;
	const uint32 afterAddress = testPageEnd;
	Report("nvmc refuses a write below the region", flash.WriteData(reinterpret_cast<uint32*>(static_cast<uintptr_t>(storeAddress)), &probeValue, 4U) == ResultStatus::invalidParameter);
	Report("nvmc refuses a write after the region", flash.WriteData(reinterpret_cast<uint32*>(static_cast<uintptr_t>(afterAddress)), &probeValue, 4U) == ResultStatus::invalidParameter);
	Report("nvmc refuses a write to the UICR", flash.WriteData(reinterpret_cast<uint32*>(static_cast<uintptr_t>(uicrAddress)), &probeValue, 4U) == ResultStatus::invalidParameter);
	Report("nvmc refuses an erase below the region", flash.SectorErase(flash.GetSectorNumber(storeStart)) == ResultStatus::invalidParameter);

	// The test page is left erased for the next run.
	Report("nvmc erase test page again", flash.SectorErase(sector) == ResultStatus::ok);
}


// KeyValueStore: over InternalFlash on the two store pages. A value is written, the store is mounted again, and the value is read back.
void RunStoreTests() {
	InternalFlash<AFlash>::FlashRegion region{ storeStart, storeSize };
	Report("store init on the two pages", part.Init(flash, region, storeProtectedEnd, 0U, 0U) == ResultStatus::ok);

	Report("store init KeyValueStore", store.Init(part) == ResultStatus::ok);

	std::array<uint8, 8> payload{ 0x4BU, 0x56U, 0x41U, 0x4CU, 0x01U, 0x02U, 0x03U, 0x04U };
	Report("store write", store.Write(storeKey, std::span<const uint8>(payload.data(), payload.size())) == ResultStatus::ok);

	// The store is mounted again over the same pages, as after a reset.
	Report("store re-mount", remounted.Init(part) == ResultStatus::ok);

	std::array<uint8, storePayloadBytes> readBack{};
	uint32 length = 0U;
	ResultStatus status = remounted.Read(storeKey, std::span<uint8>(readBack.data(), readBack.size()), length);
	bool same = status == ResultStatus::ok && length == payload.size();
	for (uint32 index = 0U; same && index < payload.size(); index++) {
		if (readBack[index] != payload[index]) {
			same = false;
		}
	}

	Report("store read back after re-mount", same);
}


}


void Run() {
	rtt.Start();
	System::SetWriteHandler([](const char* text, size_t length) {
		rtt.Write(text, length);
	});
	System::SetReadHandler([]() -> int {
		return rtt.Read();
	});

	Out() << "nRF52840 analog test" << Console::endl;
	RunPowerTests();
	RunAdcTests();
	RunCompTests();
	RunNvmcTests();
	RunStoreTests();

	Out() << "summary: " << passCount << " PASS, " << failCount << " FAIL" << Console::endl;
	Out() << (failCount == 0U ? "ANALOG TEST PASS" : "ANALOG TEST FAIL") << Console::endl;
}


}
