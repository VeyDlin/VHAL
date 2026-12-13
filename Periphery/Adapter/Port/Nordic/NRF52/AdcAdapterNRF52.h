#pragma once
#include <Adapter/AdcAdapter.h>
#include <Adapter/Port/Nordic/NRF52/Helper/SaadcConversion.h>
#include <nrf52/nrf52_erratas.h>
#include <Utilities/Time/Ticks.h>
#include <cstdint>


using AAdc = class AdcAdapterNRF52;


// ADC on the nRF52840 SAADC peripheral, with EasyDMA (the result buffer must be in RAM) and blocking conversions. The regular group is
// one scan: each SAMPLE converts every channel of the group once, and the results go to the buffer in rank order.
//
// The channel model. The contract's channel number is the input of the SAADC, not a pin:
//   0 to 7   AIN0 to AIN7 (the pins are the caller's: the caller sets the pin to input with the input buffer disconnected)
//   8        VDD, the supply, through the internal divider of the SAADC
//   9        VDDHDIV5, the high-voltage supply divided by five
// The SAADC has eight channel slots (CH[0] to CH[7]), so a regular group holds at most eight channels. Rank n uses slot n - 1, so the
// SAADC's scan of the slots gives the results in rank order (the scan order of the slots is the order of their numbers).
//
// Not in the contract, and given by SetChannelSettings() per rank: the gain, the reference, and the negative input of a differential
// channel. The contract's RegularChannel holds the channel and the sampling time only. Call SetChannelSettings() and SetOversample()
// before ConfigRegularGroup(), which writes the slots. A differential channel takes an AIN negative input (0 to 7), not VDD.
//
// Resolution 8, 10, 12 and 14 bits; the data alignment is right only (the SAADC has no left alignment). Oversampling (SetOversample) is
// the hardware average of 2 to 256 samples, and it turns on the burst of each slot (nrfx_saadc.c lines 518 to 527: the burst is implicit
// when the oversampling is on).
//
// Refused by this port. A scan of more than one channel needs ScanMode::Enable: ScanMode::Disable takes one channel. The injected group,
// the analog watchdogs (the SAADC compares per channel, LIMIT in each CH, which the contract's one-watchdog model does not map) and the
// sampling event return notSupported. ReadByteArrayAsync returns notSupported; the conversion is blocking.
//
// Errata. nrfx applies errata 212 with an undocumented register sequence (nrfx_saadc.c lines 122 to 146, applied at lines 300 to 302, the
// predicate nrf52_erratas.h line 10834). Errata 74 concerns a spurious STARTED event during calibration (nrfx_saadc.c lines 1093 to 1100);
// this port starts no conversion while calibrating, so the event cannot occur. Errata 233 and 236 are applied by nrfx to the nRF54 and
// nRF92 parts only (nrfx_saadc.c lines 883 to 886 and 400 to 402), so they are not applied here.
//
// SoftDevice. The SoftDevice does not own the SAADC in the sense of sd_power_* or sd_flash_*; see the wiki page for what changes.
class AdcAdapterNRF52 : public AdcAdapter<NRF_SAADC_Type> {
public:
	// The contract's channel numbers of the internal inputs. AIN0 to AIN7 are 0 to 7.
	static constexpr uint8 channelVdd = 8U;
	static constexpr uint8 channelVddHdiv5 = 9U;
	static constexpr uint8 channelNumberCount = 10U;

	// The channel slots of the SAADC, and the rank of the regular group that reaches all of them.
	static constexpr uint8 slotCount = 8U;

	// The negative input of a single-ended channel. A differential negative input is an AIN number, 0 to 7.
	static constexpr uint8 noNegativeInput = 0xFFU;


	enum class Gain : uint8 { Sixth, Fifth, Quarter, Third, Half, One, Two, Four };
	enum class Reference : uint8 { Internal, Vdd4 };
	enum class Oversample : uint8 { Bypass, Times2, Times4, Times8, Times16, Times32, Times64, Times128, Times256 };


	struct ChannelSettings {
		Gain gain = Gain::Sixth;
		Reference reference = Reference::Internal;
		uint8 negativeChannel = noNegativeInput;
	};


private:
	// The register values of the enumerations, in the order of the enumerations (MDK nrf52840_bitfields.h, as named there).
	static constexpr uint32 gainFields[] = {
		SAADC_CH_CONFIG_GAIN_Gain1_6, SAADC_CH_CONFIG_GAIN_Gain1_5, SAADC_CH_CONFIG_GAIN_Gain1_4, SAADC_CH_CONFIG_GAIN_Gain1_3,
		SAADC_CH_CONFIG_GAIN_Gain1_2, SAADC_CH_CONFIG_GAIN_Gain1,   SAADC_CH_CONFIG_GAIN_Gain2,   SAADC_CH_CONFIG_GAIN_Gain4
	};

	static constexpr SaadcConversion::GainFraction gainFractions[] = {
		{ 1U, 6U }, { 1U, 5U }, { 1U, 4U }, { 1U, 3U }, { 1U, 2U }, { 1U, 1U }, { 2U, 1U }, { 4U, 1U }
	};

	static constexpr uint32 oversampleFields[] = {
		SAADC_OVERSAMPLE_OVERSAMPLE_Bypass, SAADC_OVERSAMPLE_OVERSAMPLE_Over2x,   SAADC_OVERSAMPLE_OVERSAMPLE_Over4x,
		SAADC_OVERSAMPLE_OVERSAMPLE_Over8x, SAADC_OVERSAMPLE_OVERSAMPLE_Over16x, SAADC_OVERSAMPLE_OVERSAMPLE_Over32x,
		SAADC_OVERSAMPLE_OVERSAMPLE_Over64x, SAADC_OVERSAMPLE_OVERSAMPLE_Over128x, SAADC_OVERSAMPLE_OVERSAMPLE_Over256x
	};

	static constexpr uint32 positiveFields[] = {
		SAADC_CH_PSELP_PSELP_AnalogInput0, SAADC_CH_PSELP_PSELP_AnalogInput1, SAADC_CH_PSELP_PSELP_AnalogInput2,
		SAADC_CH_PSELP_PSELP_AnalogInput3, SAADC_CH_PSELP_PSELP_AnalogInput4, SAADC_CH_PSELP_PSELP_AnalogInput5,
		SAADC_CH_PSELP_PSELP_AnalogInput6, SAADC_CH_PSELP_PSELP_AnalogInput7, SAADC_CH_PSELP_PSELP_VDD,
		SAADC_CH_PSELP_PSELP_VDDHDIV5
	};

	static constexpr uint32 negativeFields[] = {
		SAADC_CH_PSELN_PSELN_AnalogInput0, SAADC_CH_PSELN_PSELN_AnalogInput1, SAADC_CH_PSELN_PSELN_AnalogInput2,
		SAADC_CH_PSELN_PSELN_AnalogInput3, SAADC_CH_PSELN_PSELN_AnalogInput4, SAADC_CH_PSELN_PSELN_AnalogInput5,
		SAADC_CH_PSELN_PSELN_AnalogInput6, SAADC_CH_PSELN_PSELN_AnalogInput7
	};

	// The acquisition time fields, shortest first, in the order of SaadcConversion::samplingTimesNs.
	static constexpr uint32 samplingFields[] = {
		SAADC_CH_CONFIG_TACQ_3us, SAADC_CH_CONFIG_TACQ_5us, SAADC_CH_CONFIG_TACQ_10us,
		SAADC_CH_CONFIG_TACQ_15us, SAADC_CH_CONFIG_TACQ_20us, SAADC_CH_CONFIG_TACQ_40us
	};

	// The SAADC's RAM test for EasyDMA: the same bits nrfx tests (nrfx_common.h lines 187 to 190).
	static constexpr uint32 ramMask = 0xE0000000U;
	static constexpr uint32 ramBase = 0x20000000U;

	// The errata 212 registers of nrfx (nrfx_saadc.c lines 122 to 146).
	static constexpr uint32 errata212Register = 0x40007FFCU;
	static constexpr uint32 errata212Words[] = { 0x40007640U, 0x40007644U, 0x40007648U };

	ChannelSettings slotSettings[slotCount]{};
	Oversample oversample = Oversample::Bypass;
	uint8 activeChannels = 0;


public:
	AdcAdapterNRF52() : AdcAdapter(NRF_SAADC) {
	}


	~AdcAdapterNRF52() {
		if(peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}


	// The gain as the fraction the conversion uses (SaadcConversion::MillivoltsFromCode).
	static SaadcConversion::GainFraction GainOf(Gain gain) {
		return gainFractions[static_cast<uint8>(gain)];
	}


	// Sets the gain, the reference and the negative input of the slot of a rank (1 to 8). Takes effect at the next ConfigRegularGroup().
	ResultStatus SetChannelSettings(uint8 rank, ChannelSettings settings) {
		if(rank == 0U || rank > slotCount) {
			return ResultStatus::invalidParameter;
		}

		if(settings.negativeChannel != noNegativeInput && settings.negativeChannel >= channelVdd) {
			return ResultStatus::invalidParameter;
		}

		slotSettings[rank - 1U] = settings;
		return ResultStatus::ok;
	}


	// Sets the hardware average of the conversions. Takes effect at the next ConfigRegularGroup().
	ResultStatus SetOversample(Oversample level) {
		oversample = level;
		return ResultStatus::ok;
	}


	// Blocking. The SAADC is enabled for the conversion and disabled after it. The timeout of SetTimeout() bounds each wait. The offset
	// calibration does not use the channels, so it runs before any channel is configured, as nrfx's does (nrfx_saadc_offset_calibrate,
	// nrfx_saadc.c lines 827 to 857, checks only that no conversion is running).
	virtual ResultStatus Calibration() override {
		if(peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		adcHandle->ENABLE = SAADC_ENABLE_ENABLE_Enabled;
		adcHandle->EVENTS_CALIBRATEDONE = 0U;
		adcHandle->TASKS_CALIBRATEOFFSET = SAADC_TASKS_CALIBRATEOFFSET_TASKS_CALIBRATEOFFSET_Trigger;

		ResultStatus status = ResultStatus::ok;
		if(!WaitForEvent(&adcHandle->EVENTS_CALIBRATEDONE)) {
			status = ResultStatus::timeout;
		}

		adcHandle->EVENTS_CALIBRATEDONE = 0U;
		adcHandle->ENABLE = SAADC_ENABLE_ENABLE_Disabled;
		return status;
	}


	// Blocking conversion: no interrupt is enabled, so there is nothing to serve.
	virtual inline void IrqHandler() override {
	}


	// The conversion of the regular group. size is the byte count of one scan, two bytes per channel, and buffer must be in RAM.
	virtual ResultStatus ReadByteArray(uint8 *buffer, uint16 size) override {
		if(peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		if(activeChannels == 0U) {
			return ResultStatus::notReady;
		}

		const uint32 scanBytes = static_cast<uint32>(activeChannels) * 2U;
		if(static_cast<uint32>(size) != scanBytes) {
			return ResultStatus::invalidParameter;
		}

		const uint32 address = static_cast<uint32>(reinterpret_cast<uintptr_t>(buffer));
		if((address & ramMask) != ramBase || (address & 1U) != 0U) {
			return ResultStatus::invalidParameter;
		}

		adcHandle->ENABLE = SAADC_ENABLE_ENABLE_Enabled;
		ClearEvents();

		// The result buffer is set before the START task, which prepares it (MDK nrf52840.h, TASKS_START comment). The SAMPLE task then
		// converts every slot once. The buffer length is in 16-bit samples on the nRF52840 (nrf_saadc.h lines 1505 to 1509).
		adcHandle->RESULT.PTR = address;
		adcHandle->RESULT.MAXCNT = activeChannels;
		adcHandle->TASKS_START = SAADC_TASKS_START_TASKS_START_Trigger;

		ResultStatus status = ResultStatus::ok;
		if(!WaitForEvent(&adcHandle->EVENTS_STARTED)) {
			status = ResultStatus::timeout;
		} else {
			adcHandle->TASKS_SAMPLE = SAADC_TASKS_SAMPLE_TASKS_SAMPLE_Trigger;
			if(!WaitForEvent(&adcHandle->EVENTS_END)) {
				status = ResultStatus::timeout;
			}
		}

		StopAndDisable();
		return status;
	}


	virtual ResultStatus ReadByteArrayAsync(uint8 *, uint16) override {
		return ResultStatus::notSupported;
	}


	virtual void AbortRegular() override {
		adcHandle->TASKS_STOP = SAADC_TASKS_STOP_TASKS_STOP_Trigger;
	}


	virtual void AbortInjected() override {
	}


	virtual void AbortWatchDog() override {
	}


	virtual void AbortSampling() override {
	}


	virtual void AbortConfigurationReady() override {
	}


	// Turns the SAADC off. The pins are left as they are; the calibration and the slots are kept for the next SetParameters().
	virtual ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		adcHandle->TASKS_STOP = SAADC_TASKS_STOP_TASKS_STOP_Trigger;
		adcHandle->ENABLE = SAADC_ENABLE_ENABLE_Disabled;
		activeChannels = 0U;

		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}


protected:
	virtual ResultStatus Initialization() override {
		ResultStatus status = BeforeInitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		if(!SaadcConversion::IsResolution(static_cast<uint8>(parameters.resolution))) {
			return ResultStatus::invalidParameter;
		}

		if(parameters.dataAlignment == DataAlignment::Left) {
			return ResultStatus::notSupported;
		}

		adcHandle->ENABLE = SAADC_ENABLE_ENABLE_Disabled;
		if(nrf52_errata_212()) {
			ApplyErrata212();
		}

		adcHandle->RESOLUTION = ResolutionField(static_cast<uint8>(parameters.resolution));
		activeChannels = 0U;
		return AfterInitialization();
	}


	// Clears the slots beyond the group, sets the oversampling, and checks the group against the scan mode.
	virtual ResultStatus RegularInitialization(uint8 rankLength) override {
		if(rankLength == 0U || rankLength > slotCount) {
			return ResultStatus::invalidParameter;
		}

		if(parameters.scanMode == ScanMode::Disable && rankLength != 1U) {
			return ResultStatus::invalidParameter;
		}

		for(uint8 slot = 0; slot < slotCount; slot++) {
			adcHandle->CH[slot].PSELP = SAADC_CH_PSELP_PSELP_NC;
			adcHandle->CH[slot].PSELN = SAADC_CH_PSELN_PSELN_NC;
			adcHandle->CH[slot].CONFIG = 0U;
		}

		adcHandle->OVERSAMPLE = oversampleFields[static_cast<uint8>(oversample)];
		activeChannels = rankLength;
		return ResultStatus::ok;
	}


	virtual ResultStatus InjectedInitialization(uint8 rankLength) override {
		return rankLength == 0U ? ResultStatus::ok : ResultStatus::notSupported;
	}


	virtual Result<uint32> SetRegularChannel(const RegularChannel &channel, uint8 rank) override {
		if(rank == 0U || rank > slotCount || channel.channel >= channelNumberCount) {
			return { ResultStatus::invalidParameter };
		}

		const ChannelSettings &settings = slotSettings[rank - 1U];
		const bool differential = settings.negativeChannel != noNegativeInput;
		if(differential && (channel.channel >= channelVdd || settings.negativeChannel >= channelVdd)) {
			return { ResultStatus::invalidParameter };
		}

		uint32 samplingNs = 0U;
		const uint8 samplingIndex = SaadcConversion::SamplingTimeIndex(channel.maxSamplingTimeNs, samplingNs);

		const uint32 burst = oversample == Oversample::Bypass ? SAADC_CH_CONFIG_BURST_Disabled : SAADC_CH_CONFIG_BURST_Enabled;
		const uint32 mode = differential ? SAADC_CH_CONFIG_MODE_Diff : SAADC_CH_CONFIG_MODE_SE;
		const uint32 reference = settings.reference == Reference::Internal ? SAADC_CH_CONFIG_REFSEL_Internal : SAADC_CH_CONFIG_REFSEL_VDD1_4;
		const uint32 gain = gainFields[static_cast<uint8>(settings.gain)];

		const uint8 slot = static_cast<uint8>(rank - 1U);
		adcHandle->CH[slot].PSELP = positiveFields[channel.channel];
		adcHandle->CH[slot].PSELN = differential ? negativeFields[settings.negativeChannel] : SAADC_CH_PSELN_PSELN_NC;
		adcHandle->CH[slot].CONFIG = (burst << SAADC_CH_CONFIG_BURST_Pos) |
			(mode << SAADC_CH_CONFIG_MODE_Pos) |
			(samplingFields[samplingIndex] << SAADC_CH_CONFIG_TACQ_Pos) |
			(reference << SAADC_CH_CONFIG_REFSEL_Pos) |
			(gain << SAADC_CH_CONFIG_GAIN_Pos) |
			(SAADC_CH_CONFIG_RESP_Bypass << SAADC_CH_CONFIG_RESP_Pos) |
			(SAADC_CH_CONFIG_RESN_Bypass << SAADC_CH_CONFIG_RESN_Pos);

		return Ok<uint32>(samplingNs);
	}


	virtual Result<uint32> SetInjectedChannel(const InjecteChannel &, uint8) override {
		return { ResultStatus::notSupported };
	}


private:
	// Waits for an event register to be set, up to the timeout of SetTimeout(). The SAADC has no other wait for these events.
	bool WaitForEvent(volatile uint32 *event) {
		const uint32 startTick = System::GetTick32();
		while(*event == 0U) {
			if(Ticks::Exceeded(System::GetTick32(), startTick, timeout)) {
				return false;
			}
		}

		return true;
	}


	void ClearEvents() {
		adcHandle->EVENTS_STARTED = 0U;
		adcHandle->EVENTS_END = 0U;
		adcHandle->EVENTS_DONE = 0U;
		adcHandle->EVENTS_STOPPED = 0U;
	}


	// STOP, then wait for STOPPED (up to the timeout), then disable. A conversion that timed out is stopped here too.
	void StopAndDisable() {
		adcHandle->TASKS_STOP = SAADC_TASKS_STOP_TASKS_STOP_Trigger;
		WaitForEvent(&adcHandle->EVENTS_STOPPED);
		adcHandle->EVENTS_STOPPED = 0U;
		adcHandle->ENABLE = SAADC_ENABLE_ENABLE_Disabled;
	}


	// Maps the resolution in bits to the RESOLUTION field (nrfx hal/nrf_saadc.h lines 327 to 334).
	static uint32 ResolutionField(uint8 bits) {
		switch(bits) {
			case 8U:
				return SAADC_RESOLUTION_VAL_8bit;
			case 10U:
				return SAADC_RESOLUTION_VAL_10bit;
			case 12U:
				return SAADC_RESOLUTION_VAL_12bit;
			default:
				return SAADC_RESOLUTION_VAL_14bit;
		}
	}


	// Errata 212 as nrfx writes it (nrfx_saadc.c lines 122 to 146): the slot registers and the limits are saved, the three words are
	// written with the register at 0x40007FFC cleared and set, and the saved values are restored. Called before the RESOLUTION is set.
	void ApplyErrata212() {
		uint32 savedConfig[slotCount];
		uint32 savedLimit[slotCount];
		for(uint8 slot = 0; slot < slotCount; slot++) {
			savedConfig[slot] = adcHandle->CH[slot].CONFIG;
			savedLimit[slot] = adcHandle->CH[slot].LIMIT;
		}

		uint32 savedWords[3];
		for(uint8 index = 0; index < 3; index++) {
			savedWords[index] = *reinterpret_cast<volatile uint32 *>(static_cast<uintptr_t>(errata212Words[index]));
		}

		*reinterpret_cast<volatile uint32 *>(static_cast<uintptr_t>(errata212Register)) = 0U;
		*reinterpret_cast<volatile uint32 *>(static_cast<uintptr_t>(errata212Register)) = 1U;

		for(uint8 slot = 0; slot < slotCount; slot++) {
			adcHandle->CH[slot].CONFIG = savedConfig[slot];
			adcHandle->CH[slot].LIMIT = savedLimit[slot];
		}

		for(uint8 index = 0; index < 3; index++) {
			*reinterpret_cast<volatile uint32 *>(static_cast<uintptr_t>(errata212Words[index])) = savedWords[index];
		}
	}
};
