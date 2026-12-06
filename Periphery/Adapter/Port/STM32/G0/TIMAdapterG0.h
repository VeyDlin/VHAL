#pragma once
#include <Adapter/TIMAdapter.h>
#include <type_traits>




using ATIM = class TIMAdapterG0;


class TIMAdapterG0: public TIMAdapter<TIM_TypeDef> {
public:
	struct ClockDivision {
		static inline constexpr ClockDivisionOption D1 { LL_TIM_CLOCKDIVISION_DIV1 };
		static inline constexpr ClockDivisionOption D2 { LL_TIM_CLOCKDIVISION_DIV2 };
		static inline constexpr ClockDivisionOption D4 { LL_TIM_CLOCKDIVISION_DIV4 };
	};

	struct Counter {
		static inline constexpr CounterOption Up           { LL_TIM_COUNTERMODE_UP };
		static inline constexpr CounterOption Down         { LL_TIM_COUNTERMODE_DOWN };
		static inline constexpr CounterOption CenterUp     { LL_TIM_COUNTERMODE_CENTER_UP };
		static inline constexpr CounterOption CenterDown   { LL_TIM_COUNTERMODE_CENTER_DOWN };
		static inline constexpr CounterOption CenterUpDown { LL_TIM_COUNTERMODE_CENTER_UP_DOWN };
	};

	struct OutputCompare {
		static inline constexpr OutputCompareOption Frozen         { LL_TIM_OCMODE_FROZEN };
		static inline constexpr OutputCompareOption Active         { LL_TIM_OCMODE_ACTIVE };
		static inline constexpr OutputCompareOption Inactive       { LL_TIM_OCMODE_INACTIVE };
		static inline constexpr OutputCompareOption ForcedInactive { LL_TIM_OCMODE_FORCED_INACTIVE };
		static inline constexpr OutputCompareOption ForcedActive   { LL_TIM_OCMODE_FORCED_ACTIVE };
		static inline constexpr OutputCompareOption Pwm            { LL_TIM_OCMODE_PWM1 };
		static inline constexpr OutputCompareOption Pwm2           { LL_TIM_OCMODE_PWM2 };
	};

	struct Channel {
		static inline constexpr ChannelOption C1 { LL_TIM_CHANNEL_CH1, LL_TIM_CHANNEL_CH1N };
		static inline constexpr ChannelOption C2 { LL_TIM_CHANNEL_CH2, LL_TIM_CHANNEL_CH2N };
		static inline constexpr ChannelOption C3 { LL_TIM_CHANNEL_CH3, LL_TIM_CHANNEL_CH3N };
		static inline constexpr ChannelOption C4 { LL_TIM_CHANNEL_CH4, 0 };
	};

	struct Interrupt {
		static inline constexpr InterruptOption CaptureCompare1 { 1 };
		static inline constexpr InterruptOption CaptureCompare2 { 2 };
		static inline constexpr InterruptOption CaptureCompare3 { 3 };
		static inline constexpr InterruptOption CaptureCompare4 { 4 };
		static inline constexpr InterruptOption Update          { 5 };
		static inline constexpr InterruptOption Break           { 6 };
		static inline constexpr InterruptOption Trigger         { 7 };
		static inline constexpr InterruptOption Commutation     { 8 };
	};

	struct OutputTrigger {
		static inline constexpr OutputTriggerOption Reset           { LL_TIM_TRGO_RESET };
		static inline constexpr OutputTriggerOption Enable          { LL_TIM_TRGO_ENABLE };
		static inline constexpr OutputTriggerOption Update          { LL_TIM_TRGO_UPDATE };
		static inline constexpr OutputTriggerOption CaptureCompare1 { LL_TIM_TRGO_CC1IF };
		static inline constexpr OutputTriggerOption OC1REF          { LL_TIM_TRGO_OC1REF };
		static inline constexpr OutputTriggerOption OC2REF          { LL_TIM_TRGO_OC2REF };
		static inline constexpr OutputTriggerOption OC3REF          { LL_TIM_TRGO_OC3REF };
		static inline constexpr OutputTriggerOption OC4REF          { LL_TIM_TRGO_OC4REF };
	};

	struct OutputTrigger2 {
		static inline constexpr OutputTriggerOption2 Reset             { LL_TIM_TRGO2_RESET };
		static inline constexpr OutputTriggerOption2 Enable            { LL_TIM_TRGO2_ENABLE };
		static inline constexpr OutputTriggerOption2 Update            { LL_TIM_TRGO2_UPDATE };
		static inline constexpr OutputTriggerOption2 CaptureCompare1   { LL_TIM_TRGO2_CC1F };
		static inline constexpr OutputTriggerOption2 OC1REF            { LL_TIM_TRGO2_OC1 };
		static inline constexpr OutputTriggerOption2 OC2REF            { LL_TIM_TRGO2_OC2 };
		static inline constexpr OutputTriggerOption2 OC3REF            { LL_TIM_TRGO2_OC3 };
		static inline constexpr OutputTriggerOption2 OC4REF            { LL_TIM_TRGO2_OC4 };
		static inline constexpr OutputTriggerOption2 OC5REF            { LL_TIM_TRGO2_OC5 };
		static inline constexpr OutputTriggerOption2 OC6REF            { LL_TIM_TRGO2_OC6 };
		static inline constexpr OutputTriggerOption2 RisingFalling4    { LL_TIM_TRGO2_OC4_RISINGFALLING };
		static inline constexpr OutputTriggerOption2 RisingFalling6    { LL_TIM_TRGO2_OC6_RISINGFALLING };
		static inline constexpr OutputTriggerOption2 Rising4Rising6    { LL_TIM_TRGO2_OC4_RISING_OC6_RISING };
		static inline constexpr OutputTriggerOption2 Rising4Falling6   { LL_TIM_TRGO2_OC4_RISING_OC6_FALLING };
		static inline constexpr OutputTriggerOption2 Rising5Rising6    { LL_TIM_TRGO2_OC5_RISING_OC6_RISING };
		static inline constexpr OutputTriggerOption2 Rising5Falling6   { LL_TIM_TRGO2_OC5_RISING_OC6_FALLING };
	};





public:
	TIMAdapterG0() { }
	TIMAdapterG0(TIM_TypeDef *timer, uint32 busClockHz, Bitness bit = Bitness::B16): TIMAdapter(timer, busClockHz, bit) { }

	~TIMAdapterG0() {
		if(peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}



	// The dead time that the timer keeps, as set by the last ConfigBreakAndDeadTimeParameters(), after rounding.
	uint32 GetDeadTimeNs() const {
		return DecodeDeadTimeNs(LL_TIM_ReadReg(timHandle, BDTR) & TIM_BDTR_DTG);
	}



	// Turns the timer off. The counter stops and every interrupt of the timer is disabled before the timer is reset, so no
	// interrupt runs during the reset. LL_TIM_DeInit resets this timer only, through its own RCC reset bit, which also clears
	// its DMA request enables. The output compare and input capture copies are kept, as the parameters are. On a timer with
	// break, MOE is cleared before the reset, and the stored break set is cleared.
	virtual ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		LL_TIM_DisableCounter(timHandle);
		SetInterrupt(Interrupt::CaptureCompare1, false);
		SetInterrupt(Interrupt::CaptureCompare2, false);
		SetInterrupt(Interrupt::CaptureCompare3, false);
		SetInterrupt(Interrupt::CaptureCompare4, false);
		SetInterrupt(Interrupt::Update, false);
		SetInterrupt(Interrupt::Break, false);
		SetInterrupt(Interrupt::Trigger, false);
		SetInterrupt(Interrupt::Commutation, false);

		// RM0444 section 21.4.20 (TIM1_BDTR) and sections 25.5.16 and 25.6.14 put MOE under no LOCK level, so a timer with break has its
		// outputs switched off here whatever the break lock is. The write is made only when MOE is set: a BDTR write freezes LOCK, and
		// a timer whose MOE is already clear keeps LOCK unfrozen. The LOCK bits are written only once after an MCU reset, and the reset
		// of this timer does not clear them, so this function makes no claim about them.
		if(IS_TIM_BREAK_INSTANCE(timHandle) && (LL_TIM_ReadReg(timHandle, BDTR) & TIM_BDTR_MOE) != 0U) {
			LL_TIM_DisableAllOutputs(timHandle);
		}

		if(LL_TIM_DeInit(timHandle) != ErrorStatus::SUCCESS) {
			return ResultStatus::error;
		}

		breakAndDeadTimeParameters = BreakAndDeadTimeParameters();

		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}



	virtual inline void IrqHandler() override {

		// Capture compare 1 event
		if (LL_TIM_IsActiveFlag_CC1(timHandle) && LL_TIM_IsEnabledIT_CC1(timHandle)) {
			LL_TIM_ClearFlag_CC1(timHandle);
			if ((timHandle->CCMR1 & TIM_CCMR1_CC1S) != 0x00U) {
				CallInputCaptureEvent(1);
			} else {
				CallOutputCompareEvent(1);
			}
		}


		// Capture compare 2 event
		if (LL_TIM_IsActiveFlag_CC2(timHandle) && LL_TIM_IsEnabledIT_CC2(timHandle)) {
			LL_TIM_ClearFlag_CC2(timHandle);
			if ((timHandle->CCMR1 & TIM_CCMR1_CC2S) != 0x00U) {
				CallInputCaptureEvent(2);
			} else {
				CallOutputCompareEvent(2);
			}
		}


		// Capture compare 3 event
		if (LL_TIM_IsActiveFlag_CC3(timHandle) && LL_TIM_IsEnabledIT_CC3(timHandle)) {
			LL_TIM_ClearFlag_CC3(timHandle);
			if ((timHandle->CCMR2 & TIM_CCMR2_CC3S) != 0x00U) {
				CallInputCaptureEvent(3);
			} else {
				CallOutputCompareEvent(3);
			}
		}


		// Capture compare 4 event
		if (LL_TIM_IsActiveFlag_CC4(timHandle) && LL_TIM_IsEnabledIT_CC4(timHandle)) {
			LL_TIM_ClearFlag_CC4(timHandle);
			if ((timHandle->CCMR2 & TIM_CCMR2_CC4S) != 0x00U) {
				CallInputCaptureEvent(4);
			} else {
				CallOutputCompareEvent(4);
			}
		}


		// TIM Update event
		if (LL_TIM_IsActiveFlag_UPDATE(timHandle) && LL_TIM_IsEnabledIT_UPDATE(timHandle)) {
			LL_TIM_ClearFlag_UPDATE(timHandle);
			CallUpdateEvent();
		}


		// TIM Break input event
		if (LL_TIM_IsActiveFlag_BRK(timHandle) && LL_TIM_IsEnabledIT_BRK(timHandle)) {
			LL_TIM_ClearFlag_BRK(timHandle);
			CallBreakInputEvent();
		}


		// TIM Break 2 input event
		if (LL_TIM_IsActiveFlag_BRK2(timHandle) && LL_TIM_IsEnabledIT_BRK(timHandle)) {
			LL_TIM_ClearFlag_BRK2(timHandle);
			CallBreak2InputEvent();
		}


		// TIM Trigger detection event
		if (LL_TIM_IsActiveFlag_TRIG(timHandle) && LL_TIM_IsEnabledIT_TRIG(timHandle)) {
			LL_TIM_ClearFlag_TRIG(timHandle);
			CallTriggerDetectionEvent();
		}


		// TIM commutation event
		if (LL_TIM_IsActiveFlag_COM(timHandle) && LL_TIM_IsEnabledIT_COM(timHandle)) {
			LL_TIM_ClearFlag_COM(timHandle);
			CallCommutationEvent();
		}
	}



public:
	virtual inline void EnableCounter(bool enableTimerCounter) override {
		if(enableTimerCounter) {
			LL_TIM_EnableCounter(timHandle);
		} else {
			LL_TIM_DisableCounter(timHandle);
		}
	}





	virtual inline void SetChannelsState(const std::initializer_list<EnableChannelParameters>& list) override {
		uint32 enableChannels = 0;
		uint32 disableChannels = 0;

		for(auto &channel : list) {
			switch (channel.channelSelect) {
				case ChannelEnableSelect::EnablePositive:
					enableChannels |= channel.channel.Get<1>();
				break;

				case ChannelEnableSelect::EnableNegative:
					enableChannels |= channel.channel.Get<2>();
				break;

				case ChannelEnableSelect::EnableAll:
					enableChannels |= channel.channel.Get<1>();
					enableChannels |= channel.channel.Get<2>();
				break;

				case ChannelEnableSelect::DisablePositive:
					disableChannels |= channel.channel.Get<1>();
				break;

				case ChannelEnableSelect::DisableNegative:
					disableChannels |= channel.channel.Get<2>();
				break;

				case ChannelEnableSelect::DisableAll:
					disableChannels |= channel.channel.Get<1>();
					disableChannels |= channel.channel.Get<2>();
				break;
			}
		}


		if(enableChannels != 0) {
			// TODO:: alwis CC?
			LL_TIM_CC_EnableChannel(timHandle, enableChannels);
		}

		if(disableChannels != 0) {
			// TODO:: alwis CC?
			LL_TIM_CC_DisableChannel(timHandle, disableChannels);
		}
	}





	virtual inline void SetDivision(ClockDivisionOption division) override {
		if (IS_TIM_CLOCK_DIVISION_INSTANCE(timHandle)) {
			auto CR1_REG = LL_TIM_ReadReg(timHandle, CR1);
			MODIFY_REG(CR1_REG, TIM_CR1_CKD, division.Get());
			parameters.division = division;
		}
	}





	virtual inline ResultStatus SetPrescaler(uint32 prescaler) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		SystemAssert(prescaler <= 0xFFFF);
		LL_TIM_SetPrescaler(timHandle, prescaler);
		parameters.prescaler = static_cast<uint16>(prescaler);
		return ResultStatus::ok;
	}





	virtual inline void SetPeriod(uint32 period) override {
		LL_TIM_SetAutoReload(timHandle, period);
		parameters.period = period;
	}





	virtual inline void SetCompare(ChannelOption channel, uint32 compare) override {
		if(channel == Channel::C1) {
			LL_TIM_OC_SetCompareCH1(timHandle, compare);
		} else if(channel == Channel::C2) {
			LL_TIM_OC_SetCompareCH2(timHandle, compare);
		} else if(channel == Channel::C3) {
			LL_TIM_OC_SetCompareCH3(timHandle, compare);
		} else if(channel == Channel::C4) {
			LL_TIM_OC_SetCompareCH4(timHandle, compare);
		}
		outputCompareParameters[GetChannelIndex(channel)].compare = compare;
	}





	virtual inline void SetCompareMode(ChannelOption channel, OutputCompareOption mode) override {
		LL_TIM_OC_SetMode(timHandle, channel.Get<1>(), mode.Get());
	}





	virtual inline uint32 GetCapture(ChannelOption channel) override {
		if(channel == Channel::C1) {
			return LL_TIM_IC_GetCaptureCH1(timHandle);
		} else if(channel == Channel::C2) {
			return LL_TIM_IC_GetCaptureCH2(timHandle);
		} else if(channel == Channel::C3) {
			return LL_TIM_IC_GetCaptureCH3(timHandle);
		} else if(channel == Channel::C4) {
			return LL_TIM_IC_GetCaptureCH4(timHandle);
		}
		SystemAbort();
		return 0;
	}





	virtual inline void GenerateUpdateEvent() override {
		LL_TIM_GenerateEvent_UPDATE(timHandle);
	}





	virtual uint16 GetClockDivision() override {
		if(parameters.division == ClockDivision::D1) {
			return 1;
		} else if(parameters.division == ClockDivision::D2) {
			return 2;
		} else if(parameters.division == ClockDivision::D4) {
			return 4;
		}

		return 1;
	}





	virtual uint8 GetChannelIndex(ChannelOption channel) override {
		if(channel == Channel::C1) {
			return 0;
		}
		if(channel == Channel::C2) {
			return 1;
		}
		if(channel == Channel::C3) {
			return 2;
		}
		if(channel == Channel::C4) {
			return 3;
		}

		SystemAbort();
		return 0;
	}



protected:
	virtual ResultStatus Initialization() override {
		SystemAssert(parameters.prescaler <= 0xFFFF);
		SystemAssert(parameters.repetitionCounter <= 0xFF);

		auto status = BeforeInitialization();
		if(status != ResultStatus::ok) {
			return status;
		}


		LL_TIM_InitTypeDef init = {
			.Prescaler = static_cast<uint16>(parameters.prescaler),
			.CounterMode = parameters.mode.Get(),
			.Autoreload = parameters.period,
			.ClockDivision = parameters.division.Get(),
			.RepetitionCounter = static_cast<uint8>(parameters.repetitionCounter)
		};

		if(LL_TIM_Init(timHandle, &init) != ErrorStatus::SUCCESS) {
			return ResultStatus::error;
		}

		// TODO: ??
		LL_TIM_DisableARRPreload(timHandle);

		if (parameters.outputTrigger.Get() != 0) {
			LL_TIM_SetTriggerOutput(timHandle, parameters.outputTrigger.Get());
		}

		if (IS_TIM_TRGO2_INSTANCE(timHandle) && parameters.outputTrigger2.Get() != 0) {
			LL_TIM_SetTriggerOutput2(timHandle, parameters.outputTrigger2.Get());
		}

		return AfterInitialization();
	}





	virtual ResultStatus OutputCompareInitialization(const std::initializer_list<OutputCompareParameters>& list) override {
		for(auto &channel : list) {
			LL_TIM_OC_EnablePreload(timHandle, channel.channel.Get<1>()); // TODO: only 1 ??

			LL_TIM_OC_InitTypeDef init = {
				.OCMode = channel.mode.Get(),

				.OCState = CastState(channel.positive.state),
				.OCNState = CastState(channel.negative.state),

				.CompareValue = channel.compare,

				.OCPolarity = CastPolarity(channel.positive.polarity),
				.OCNPolarity = CastPolarity(channel.negative.polarity),

				.OCIdleState = CastIdleState(channel.positive.idleState),
				.OCNIdleState = CastIdleState(channel.negative.idleState)
			};
			LL_TIM_OC_DisableFast(timHandle, channel.channel.Get<2>()); // TODO: channel 2 ??

			if(LL_TIM_OC_Init(timHandle, channel.channel.Get<1>(), &init) != ErrorStatus::SUCCESS) {
				return ResultStatus::error;
			}
		}

		// TODO: ClockSource?
		//LL_TIM_SetClockSource(timHandle, LL_TIM_CLOCKSOURCE_INTERNAL);

		// TODO: Add Master Slave Mode to settings
		LL_TIM_DisableMasterSlaveMode(timHandle);

		if(timHandle == TIM1) {
			LL_TIM_EnableAllOutputs(timHandle);
		}
		
		return ResultStatus::ok;
	}





	// Input capture on the G0 timers, from RM0444. Section 22.3.5 (TIM2 to TIM4) and 21.3.7 (TIM1) describe the four channels.
	// Section 24.3.5 (TIM14) and 25.4.6 (TIM15 to TIM17) describe TIM14, TIM16 and TIM17 with one channel, and TIM15 with two.
	// The select, prescaler and filter are in the CCMRx byte of the channel (IC1F in bits 7 to 4, as in the F4). The polarity
	// is CC1P and CC1NP in TIMx_CCER (section 22.4.11, TIM2 to TIM4): 00 rising, 01 falling and 11 both edges. 10 is
	// reserved. The remapping is in the option registers, which this port does not write, so a nonzero remapping is refused.
	// Every channel is checked before any is written, so a list with one refused channel changes nothing.
	virtual ResultStatus InputCaptureInitialization(const std::initializer_list<InputCaptureParameters>& list) override {
		for(const InputCaptureParameters &channel : list) {
			if (channel.remapping.Get() != 0 || GetChannelIndex(channel.channel) >= GetChannelCount()) {
				return ResultStatus::notSupported;
			}
		}

		for(const InputCaptureParameters &channel : list) {
			Apply(timHandle, channel);
		}

		return ResultStatus::ok;
	}


	// The number of channels of the timer: TIM14, TIM16 and TIM17 have one, TIM15 has two, the others have four.
	uint8 GetChannelCount() const {
#if defined(TIM14)
		if (timHandle == TIM14) {
			return 1;
		}
#endif
#if defined(TIM15)
		if (timHandle == TIM15) {
			return 2;
		}
#endif
#if defined(TIM16)
		if (timHandle == TIM16) {
			return 1;
		}
#endif
#if defined(TIM17)
		if (timHandle == TIM17) {
			return 1;
		}
#endif
		return 4;
	}





	// The break, its filter and polarity, the dead time, AOE, OSSI, OSSR and LOCK of RM0444 section 21.4.20 (TIM1_BDTR), with sections
	// 25.5.16 and 25.6.14 for TIM15 to TIM17. Break 2 is on TIM1 only, which the device macro IS_TIM_BKIN2_INSTANCE names.
	virtual ResultStatus BreakAndDeadTimeInitialization(const BreakAndDeadTimeParameters& value) override {
		if(!IS_TIM_BREAK_INSTANCE(timHandle)) {
			return ResultStatus::notSupported;
		}

		if(!IS_TIM_BKIN2_INSTANCE(timHandle) && (value.break2Enable || value.break2Filter != 0)) {
			return ResultStatus::notSupported;
		}

		// BRKIN2 must only be used with OSSR = OSSI = 1 (RM0444 section 21.4.20, the note of bit 24 BK2E).
		if(value.break2Enable && (!value.offStateIdle || !value.offStateRun)) {
			return ResultStatus::invalidParameter;
		}

		// Without the kernel clock the dead time cannot be converted, and a zero DTG would remove it.
		if(inputBusClockHz == 0U && value.deadTimeNs != 0U) {
			return ResultStatus::invalidParameter;
		}

		uint32 generatorValue = 0;
		if(!EncodeDeadTime(value.deadTimeNs, generatorValue)) {
			return ResultStatus::outOfRange;
		}

		// BDTR is composed here and written once. MOE, and the bidirectional and disarm bits that the struct does not carry, are kept
		// from the register, so a call does not clear an output that is on, nor a bit of the break set by another code. mainOutput sets
		// MOE after the write. RM0444 section 21.4.20 gives the bit positions.
		constexpr uint32 keptBits = TIM_BDTR_MOE | TIM_BDTR_BKBID | TIM_BDTR_BK2BID | TIM_BDTR_BKDSRM | TIM_BDTR_BK2DSRM;
		uint32 oldWord = LL_TIM_ReadReg(timHandle, BDTR);
		uint32 newWord = (oldWord & keptBits) | generatorValue |
			(value.breakEnable ? TIM_BDTR_BKE : 0U) |
			(value.breakPolarity == BreakPolarity::High ? TIM_BDTR_BKP : 0U) |
			(static_cast<uint32>(value.breakFilter) << TIM_BDTR_BKF_Pos) |
			(value.break2Enable ? TIM_BDTR_BK2E : 0U) |
			(value.break2Polarity == BreakPolarity::High ? TIM_BDTR_BK2P : 0U) |
			(static_cast<uint32>(value.break2Filter) << TIM_BDTR_BK2F_Pos) |
			(value.automaticOutput ? TIM_BDTR_AOE : 0U) |
			(value.offStateIdle ? TIM_BDTR_OSSI : 0U) |
			(value.offStateRun ? TIM_BDTR_OSSR : 0U) |
			(static_cast<uint32>(value.lockLevel) << TIM_BDTR_LOCK_Pos);

		// The fields that the LOCK level in the register freezes cannot change, and a change to one returns error before the write.
		if(((oldWord ^ newWord) & GetFrozenBits(oldWord)) != 0U) {
			return ResultStatus::error;
		}

		LL_TIM_WriteReg(timHandle, BDTR, newWord);

		// Any write of BDTR can set LOCK, including the MOE write of OutputCompareInitialization, and whether the register keeps a
		// LOCK is known only after the write. So the register is read back, and every bit must match but these: MOE, which a break
		// clears on its own, and the bits whose RM0444 note says that a write takes one APB clock cycle to become effective, which are
		// BKBID, BK2BID, BKDSRM, BK2DSRM, BKE, BKP, BK2E and BK2P (sections 21.4.20, 25.5.16 and 25.6.14).
		constexpr uint32 uncheckedBits = TIM_BDTR_MOE | TIM_BDTR_BKBID | TIM_BDTR_BK2BID | TIM_BDTR_BKDSRM | TIM_BDTR_BK2DSRM |
			TIM_BDTR_BKE | TIM_BDTR_BKP | TIM_BDTR_BK2E | TIM_BDTR_BK2P;
		if(((LL_TIM_ReadReg(timHandle, BDTR) ^ newWord) & ~uncheckedBits) != 0U) {
			return ResultStatus::error;
		}

		if(value.mainOutput) {
			LL_TIM_EnableAllOutputs(timHandle);
		}

		return ResultStatus::ok;
	}





	virtual ResultStatus SetInterrupt(InterruptOption interrupt, bool enable) {
		if(interrupt == Interrupt::CaptureCompare1) {
			if (enable) {
				LL_TIM_EnableIT_CC1(timHandle);
			} else {
				LL_TIM_DisableIT_CC1(timHandle);
			}
		} else if(interrupt == Interrupt::CaptureCompare2) {
			if (enable) {
				LL_TIM_EnableIT_CC2(timHandle);
			} else {
				LL_TIM_DisableIT_CC2(timHandle);
			}
		} else if(interrupt == Interrupt::CaptureCompare3) {
			if (enable) {
				LL_TIM_EnableIT_CC3(timHandle);
			} else {
				LL_TIM_DisableIT_CC3(timHandle);
			}
		} else if(interrupt == Interrupt::CaptureCompare4) {
			if (enable) {
				LL_TIM_EnableIT_CC4(timHandle);
			} else {
				LL_TIM_DisableIT_CC4(timHandle);
			}
		} else if(interrupt == Interrupt::Update) {
			if (enable) {
				LL_TIM_EnableIT_UPDATE(timHandle);
			} else {
				LL_TIM_DisableIT_UPDATE(timHandle);
			}
		} else if(interrupt == Interrupt::Break) {
			if (enable) {
				LL_TIM_EnableIT_BRK(timHandle);
			} else {
				LL_TIM_DisableIT_BRK(timHandle);
			}
		} else if(interrupt == Interrupt::Trigger) {
			if (enable) {
				LL_TIM_EnableIT_TRIG(timHandle);
			} else {
				LL_TIM_DisableIT_TRIG(timHandle);
			}
		} else if(interrupt == Interrupt::Commutation) {
			if (enable) {
				LL_TIM_EnableIT_COM(timHandle);
			} else {
				LL_TIM_DisableIT_COM(timHandle);
			}
		}
		return ResultStatus::ok;
	}



private:
	constexpr uint32 CastPolarity(Polarity polarity) const {
		switch (polarity) {
			case Polarity::High: return LL_TIM_OCPOLARITY_HIGH;
			case Polarity::Low: return LL_TIM_OCPOLARITY_LOW;
		}
		SystemAbort();
		return 0;
	}



	constexpr uint32 CastState(State state) const {
		switch (state) {
			case State::Enable: return LL_TIM_OCSTATE_ENABLE;
			case State::Disable: return LL_TIM_OCSTATE_DISABLE;
		}
		SystemAbort();
		return 0;
	}



	constexpr uint32 CastIdleState(IdleState idleState) const {
		switch (idleState) {
			case IdleState::High: return LL_TIM_OCIDLESTATE_HIGH;
			case IdleState::Low: return LL_TIM_OCIDLESTATE_LOW;
		}
		SystemAbort();
		return 0;
	}



	// The input select: direct, indirect or TRC, in the CCMR1 or CCMR2 byte of the channel.
	template<typename Parameters>
	static constexpr uint32 CastInputSelection(const Parameters& channel) {
		using Selection = std::remove_cvref_t<decltype(channel.selection)>;
		switch (channel.selection) {
			case Selection::Direct:   return LL_TIM_ACTIVEINPUT_DIRECTTI;
			case Selection::Indirect: return LL_TIM_ACTIVEINPUT_INDIRECTTI;
			case Selection::TRC:      return LL_TIM_ACTIVEINPUT_TRC;
		}
		SystemAbort();
		return 0;
	}



	// The CC1P and CC1NP pair that selects the edge. Both edges is the pair 1 and 1 (RM0444, the CCxP and CCxNP description
	// of TIMx_CCER).
	template<typename Parameters>
	static constexpr uint32 CastInputPolarity(const Parameters& channel) {
		using Polarity = std::remove_cvref_t<decltype(channel.polarity)>;
		switch (channel.polarity) {
			case Polarity::Rising:        return LL_TIM_IC_POLARITY_RISING;
			case Polarity::Falling:       return LL_TIM_IC_POLARITY_FALLING;
			case Polarity::RisingFalling: return LL_TIM_IC_POLARITY_BOTHEDGE;
		}
		SystemAbort();
		return 0;
	}



	// Writes the active input, prescaler, filter and polarity of the channel. The values are LL values, as this header
	// defines them.
	template<typename HandleType, typename Parameters>
	static void Apply(HandleType *timHandle, const Parameters& channel) {
		LL_TIM_IC_SetActiveInput(timHandle, channel.channel.template Get<1>(), CastInputSelection(channel));
		LL_TIM_IC_SetPrescaler(timHandle, channel.channel.template Get<1>(), channel.prescaler.Get());
		LL_TIM_IC_SetFilter(timHandle, channel.channel.template Get<1>(), channel.filter.Get());
		LL_TIM_IC_SetPolarity(timHandle, channel.channel.template Get<1>(), CastInputPolarity(channel));
	}



	// Converts a dead time to the DTG[7:0] value of RM0444 section 21.4.20 (TIM1_BDTR), rounded up to the next value the generator can
	// express. The clock tDTS is the timer kernel clock divided by CKD (section 21.4.1). A dead time above the largest value, DTG 255 at
	// 1008 tDTS, returns false, and nothing is clamped. The four ranges of DTG[7:5] are: 0xx gives DTG x tDTS; 10x gives (64 + DTG[5:0])
	// x 2 tDTS; 110 gives (32 + DTG[4:0]) x 8 tDTS; 111 gives (32 + DTG[4:0]) x 16 tDTS. TIM15 to TIM17 have the same encoding (sections
	// 25.5.16 and 25.6.14).
	bool EncodeDeadTime(uint32 deadTimeNs, uint32& generatorValue) const {
		uint64 denominator = 1000000000ULL * GetDeadTimeClockDivider();
		uint64 ticks = (static_cast<uint64>(deadTimeNs) * inputBusClockHz + denominator - 1U) / denominator;

		if(ticks <= 127U) {
			generatorValue = static_cast<uint32>(ticks);
		} else if(ticks <= 254U) {
			generatorValue = static_cast<uint32>((ticks + 1U) / 2U + 64U);
		} else if(ticks <= 504U) {
			generatorValue = static_cast<uint32>((ticks + 7U) / 8U + 160U);
		} else if(ticks <= 1008U) {
			generatorValue = static_cast<uint32>((ticks + 15U) / 16U + 192U);
		} else {
			return false;
		}

		return true;
	}



	// The dead time that the timer inserts, in whole nanoseconds rounded up, so it is never shorter than the set value.
	uint32 DecodeDeadTimeNs(uint32 generatorValue) const {
		uint64 ticks = 0;
		if(generatorValue <= 127U) {
			ticks = generatorValue;
		} else if(generatorValue <= 191U) {
			ticks = (64U + (generatorValue & 0x3FU)) * 2U;
		} else if(generatorValue <= 223U) {
			ticks = (32U + (generatorValue & 0x1FU)) * 8U;
		} else {
			ticks = (32U + (generatorValue & 0x1FU)) * 16U;
		}

		if(inputBusClockHz == 0U) {
			return 0;
		}

		uint64 numerator = ticks * GetDeadTimeClockDivider() * 1000000000ULL;
		return static_cast<uint32>((numerator + inputBusClockHz - 1U) / inputBusClockHz);
	}



	// CKD[1:0] of CR1 (RM0444 section 21.4.1): 00 is tDTS = tCK_INT, 01 is 2 x, 10 is 4 x. The reserved value 11 is read as 1.
	uint64 GetDeadTimeClockDivider() const {
		uint32 division = LL_TIM_GetClockDivision(timHandle);
		if(division == LL_TIM_CLOCKDIVISION_DIV2) {
			return 2U;
		}

		if(division == LL_TIM_CLOCKDIVISION_DIV4) {
			return 4U;
		}

		return 1U;
	}



	// The BDTR bits that the LOCK level in the register freezes, RM0444 section 21.4.20 for TIM1 and sections 25.5.16 and 25.6.14 for
	// TIM15 to TIM17. Level 1 freezes LOCK, DTG, BKE, BKP, AOE, BK2E, BK2P, BKF and BK2F. Level 2 adds OSSI and OSSR. Level 3 adds no
	// BDTR bit, and MOE is in no level. Level 0 freezes nothing here: whether the LOCK bits can still be written is not visible in the
	// register, so the read-back covers it.
	// RM0444 is not consistent on OSSI and OSSR: the LOCK field lists them under level 1, while their own bit notes and level 2 say
	// level 2. This follows the bit notes, and so does ST's LL driver: the OSSRState and OSSIState notes of LL_TIM_BDTR_InitTypeDef in
	// stm32g0xx_ll_tim.h say level 2. If a level 1 part does freeze them, the write leaves them as they were, and the read-back
	// returns error.
	uint32 GetFrozenBits(uint32 word) const {
		uint32 level = (word & TIM_BDTR_LOCK) >> TIM_BDTR_LOCK_Pos;
		uint32 frozen = 0U;

		if(level >= 1U) {
			frozen |= TIM_BDTR_LOCK | TIM_BDTR_DTG | TIM_BDTR_BKE | TIM_BDTR_BKP | TIM_BDTR_AOE | TIM_BDTR_BK2E | TIM_BDTR_BK2P |
				TIM_BDTR_BKF | TIM_BDTR_BK2F;
		}

		if(level >= 2U) {
			frozen |= TIM_BDTR_OSSI | TIM_BDTR_OSSR;
		}

		return frozen;
	}
};















