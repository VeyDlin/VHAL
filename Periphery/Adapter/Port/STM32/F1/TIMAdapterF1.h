#pragma once
#include <Adapter/TIMAdapter.h>


// TIM adapter for STM32F1. It covers the advanced timers TIM1 and TIM8, the general purpose timers TIM2 to TIM5, and the basic
// timers TIM6 and TIM7. TIM8, TIM5, TIM6 and TIM7 exist only on the high density and connectivity parts. The adapter asks the
// device header which capabilities each timer has (RM0008 sections 14, 15 and 17), so a timer the part lacks is never written.
//
// Each timer has its own capabilities:
//   - TIM1 and TIM8 (advanced): four channels with complementary outputs, break, commutation and the repetition counter.
//   - TIM2 to TIM5 (general purpose): four channels, trigger and update events, and no break or commutation events.
//   - TIM6 and TIM7 (basic): no channels, and update events only. The channel, trigger, break and commutation calls are
//     refused with notSupported, or do nothing where the call has no status.
//
// The BSP must do the following before the first Initialization():
//   - Enable the bus clock of each timer it uses: LL_APB2_GRP1_PERIPH_TIM1 and LL_APB2_GRP1_PERIPH_TIM8 on APB2, and
//     LL_APB1_GRP1_PERIPH_TIM2 to LL_APB1_GRP1_PERIPH_TIM7 on APB1. Without the clock, register writes are dropped.
//   - Route each timer vector to IrqHandler() of the adapter that owns the timer. Every TIM1 and TIM8 vector serves one
//     timer only: TIM1_BRK (24), TIM1_UP (25), TIM1_TRG_COM (26), TIM1_CC (27), TIM8_BRK (43), TIM8_UP (44), TIM8_TRG_COM (45)
//     and TIM8_CC (46). TIM2, TIM3, TIM4, TIM5, TIM6 and TIM7 have one vector each (28, 29, 30, 50, 54 and 55).
//   - Select the remapping of the timer pins in AFIO with the LL_GPIO_AF_*_TIMx functions. The adapter does not write AFIO,
//     so a non-zero remapping in the input capture parameters is refused.
//   - The adapter never touches NVIC: it does not set priorities and does not enable or disable vectors.
//
// Break and dead time: only the timers whose device header gives them a break input (IS_TIM_BREAK_INSTANCE) have BDTR, so the others
// return notSupported. The part has no break filter and no break 2 (RM0008 14.4.18), so a nonzero filter or a break 2 is refused.


using ATIM = class TIMAdapterF1;


class TIMAdapterF1: public TIMAdapter<TIM_TypeDef> {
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
		static inline constexpr OutputCompareOption Toggle         { LL_TIM_OCMODE_TOGGLE };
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


	struct InputPrescaler {
		static inline constexpr InputPrescalerOption Div1 { LL_TIM_ICPSC_DIV1 };
		static inline constexpr InputPrescalerOption Div2 { LL_TIM_ICPSC_DIV2 };
		static inline constexpr InputPrescalerOption Div4 { LL_TIM_ICPSC_DIV4 };
		static inline constexpr InputPrescalerOption Div8 { LL_TIM_ICPSC_DIV8 };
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


public:
	TIMAdapterF1() { }


	TIMAdapterF1(TIM_TypeDef *timer, uint32 busClockHz, Bitness bit = Bitness::B16): TIMAdapter(timer, busClockHz, bit) { }


	~TIMAdapterF1() {
		if(peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}


	// Turns the timer off. The counter stops and every interrupt of the timer is disabled before the timer is reset, so no
	// interrupt runs during the reset. LL_TIM_DeInit resets this timer only, through its own RCC reset bit (stm32f1xx_ll_tim.c),
	// which also clears its registers and its DMA request enables. The output compare and input capture copies are kept, as the
	// parameters are.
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

		// MOE is in no LOCK level (RM0008 14.4.18, bits 9:8), so a timer with BDTR has its outputs switched off here whatever the lock
		// is. The write is made only when MOE is set, so a timer whose MOE is already clear is not written, and LOCK is not frozen by this call.
		if(IsAdvancedTimer() && (LL_TIM_ReadReg(timHandle, BDTR) & TIM_BDTR_MOE) != 0U) {
			LL_TIM_DisableAllOutputs(timHandle);
		}

		if(LL_TIM_DeInit(timHandle) != ErrorStatus::SUCCESS) {
			return ResultStatus::error;
		}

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


		// TIM Break input event. Only the advanced timers have the flag, so the others never set it.
		if (LL_TIM_IsActiveFlag_BRK(timHandle) && LL_TIM_IsEnabledIT_BRK(timHandle)) {
			LL_TIM_ClearFlag_BRK(timHandle);
			CallBreakInputEvent();
		}


		// TIM Trigger detection event
		if (LL_TIM_IsActiveFlag_TRIG(timHandle) && LL_TIM_IsEnabledIT_TRIG(timHandle)) {
			LL_TIM_ClearFlag_TRIG(timHandle);
			CallTriggerDetectionEvent();
		}


		// TIM commutation event. Only the advanced timers have the flag, so the others never set it.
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
		if(!HasChannels()) {
			return;
		}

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
			LL_TIM_CC_EnableChannel(timHandle, enableChannels);
		}

		if(disableChannels != 0) {
			LL_TIM_CC_DisableChannel(timHandle, disableChannels);
		}
	}


	virtual inline void SetDivision(ClockDivisionOption division) override {
		if (IS_TIM_CLOCK_DIVISION_INSTANCE(timHandle)) {
			LL_TIM_SetClockDivision(timHandle, division.Get());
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
		if(!HasChannels()) {
			return;
		}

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
		if(!HasChannels()) {
			return;
		}

		LL_TIM_OC_SetMode(timHandle, channel.Get<1>(), mode.Get());
	}


	virtual inline uint32 GetCapture(ChannelOption channel) override {
		if(!HasChannels()) {
			return 0;
		}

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


	// The dead time that the timer keeps, as set by the last ConfigBreakAndDeadTimeParameters(), after rounding.
	uint32 GetDeadTimeNs() const {
		if(!IsAdvancedTimer()) {
			return 0;
		}

		return DecodeDeadTimeNs(LL_TIM_ReadReg(timHandle, BDTR) & TIM_BDTR_DTG);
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

		// ARR preload is off: a SetPeriod() write takes effect at once, not at the next update event.
		LL_TIM_DisableARRPreload(timHandle);

		return AfterInitialization();
	}


	virtual ResultStatus OutputCompareInitialization(const std::initializer_list<OutputCompareParameters>& list) override {
		if(!HasChannels()) {
			return ResultStatus::notSupported;
		}

		for(auto &channel : list) {
			LL_TIM_OC_EnablePreload(timHandle, channel.channel.Get<1>());

			LL_TIM_OC_InitTypeDef init = {
				.OCMode = channel.mode.Get(),

				.OCState = LL_TIM_OCSTATE_DISABLE,
				.OCNState = LL_TIM_OCSTATE_DISABLE,

				.CompareValue = channel.compare,

				.OCPolarity = LL_TIM_OCPOLARITY_HIGH,
				.OCNPolarity = LL_TIM_OCPOLARITY_HIGH,

				.OCIdleState = LL_TIM_OCIDLESTATE_LOW,
				.OCNIdleState = LL_TIM_OCIDLESTATE_LOW
			};
			LL_TIM_OC_DisableFast(timHandle, channel.channel.Get<1>());

			if(LL_TIM_OC_Init(timHandle, channel.channel.Get<1>(), &init) != ErrorStatus::SUCCESS) {
				return ResultStatus::error;
			}
		}

		// TODO: Add Trigger to settings
		LL_TIM_SetTriggerOutput(timHandle, LL_TIM_TRGO_RESET);

		// TODO: Add Master Slave Mode to settings
		LL_TIM_DisableMasterSlaveMode(timHandle);

		// The main output enable exists on the advanced timers only, so the general and basic timers skip it.
		if(IsAdvancedTimer()) {
			LL_TIM_EnableAllOutputs(timHandle);
		}


		return ResultStatus::ok;
	}


	// The whole list is checked before the first register write, so a refused entry leaves every channel as it was.
	// F1 has no both-edge input on any timer. RM0008 section 14.4.9 gives CCxNP the complementary output meaning only, and
	// CCxP alone picks the rising or the falling edge. Section 15.4.9 reserves the bits where CCxNP would sit on TIM2 to
	// TIM5, and the both-edge setting of section 16.4.7 exists on TIM9 to TIM14 only, which this adapter does not cover. So both edges
	// are refused on every channel, and the adapter never writes CCxNP for an input.
	virtual ResultStatus InputCaptureInitialization(const std::initializer_list<InputCaptureParameters>& list) override {
		if(!HasChannels()) {
			return ResultStatus::notSupported;
		}

		for(const InputCaptureParameters &channel : list) {
			if(channel.remapping.Get() != 0) {
				return ResultStatus::notSupported;
			}
			if(channel.polarity == InputPolarity::RisingFalling) {
				return ResultStatus::notSupported;
			}
		}

		for(const InputCaptureParameters &channel : list) {
			uint32 channelBit = channel.channel.Get<1>();

			LL_TIM_IC_SetActiveInput(timHandle, channelBit, CastInputSelection(channel.selection));
			LL_TIM_IC_SetPrescaler(timHandle, channelBit, channel.prescaler.Get());
			LL_TIM_IC_SetFilter(timHandle, channelBit, channel.filter.Get());
			LL_TIM_IC_SetPolarity(timHandle, channelBit, CastInputPolarity(channel.polarity));
		}

		return ResultStatus::ok;
	}


	virtual ResultStatus BreakAndDeadTimeInitialization(const BreakAndDeadTimeParameters& value) override {
		if(!IsAdvancedTimer()) {
			return ResultStatus::notSupported;
		}

		// BDTR of the part ends at bit 15, so it has no break filter and no break 2 (RM0008 14.4.18). A request for either is refused.
		if(value.breakFilter != 0 || value.break2Enable || value.break2Filter != 0) {
			return ResultStatus::notSupported;
		}

		// Without the kernel clock the dead time cannot be converted, and a zero DTG would remove it.
		if(inputBusClockHz == 0U && value.deadTimeNs != 0U) {
			return ResultStatus::invalidParameter;
		}

		uint32 generatorValue = 0;
		if(!EncodeDeadTime(value.deadTimeNs, generatorValue)) {
			return ResultStatus::outOfRange;
		}

		// BDTR is composed here and written once, with every field of the part. MOE is kept from the register, so a call without
		// mainOutput does not clear an output that is on, and mainOutput sets MOE after the write.
		uint32 oldWord = LL_TIM_ReadReg(timHandle, BDTR);
		uint32 newWord = (oldWord & TIM_BDTR_MOE) | generatorValue |
			(value.breakEnable ? TIM_BDTR_BKE : 0U) |
			(value.breakPolarity == BreakPolarity::High ? TIM_BDTR_BKP : 0U) |
			(value.automaticOutput ? TIM_BDTR_AOE : 0U) |
			(value.offStateIdle ? TIM_BDTR_OSSI : 0U) |
			(value.offStateRun ? TIM_BDTR_OSSR : 0U) |
			(static_cast<uint32>(value.lockLevel) << TIM_BDTR_LOCK_Pos);

		// A change to a field that the lock level in the register protects is refused before anything is written.
		if(((oldWord ^ newWord) & GetFrozenBits(oldWord)) != 0U) {
			return ResultStatus::error;
		}

		LL_TIM_WriteReg(timHandle, BDTR, newWord);

		// The timer freezes the LOCK bits after the first write, so a lock asked for after an earlier BDTR write is not taken. The
		// readback reports that difference as error. MOE is left out, because a break clears it asynchronously. BKE and BKP are left
		// out too: RM0008 14.4.18 (bits 13 and 12) says a write to them takes one APB clock cycle to become effective, and 14.3.12
		// says to wait one APB clock before reading them back. The read may show the old value, so they are not compared.
		if(((LL_TIM_ReadReg(timHandle, BDTR) ^ newWord) & ~(TIM_BDTR_MOE | TIM_BDTR_BKE | TIM_BDTR_BKP)) != 0U) {
			return ResultStatus::error;
		}

		if(value.mainOutput) {
			LL_TIM_EnableAllOutputs(timHandle);
		}

		return ResultStatus::ok;
	}


	virtual ResultStatus SetInterrupt(InterruptOption interrupt, bool enable) override {
		if(!IsSupportedInterrupt(interrupt)) {
			// A value outside the table, or an event the timer does not have, is a caller error. Report it instead of
			// returning ok with nothing enabled.
			return ResultStatus::notSupported;
		}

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
	// The channels 1 to 4 exist on the general and advanced timers. The basic timers have none (RM0008 section 17).
	bool HasChannels() {
		return IS_TIM_CC1_INSTANCE(timHandle);
	}


	// The break and commutation events and the complementary outputs (CCxNP as output polarity) exist on the advanced
	// timers only (RM0008 section 14).
	bool IsAdvancedTimer() const {
		return IS_TIM_BREAK_INSTANCE(timHandle);
	}


	bool IsSupportedInterrupt(InterruptOption interrupt) {
		if(interrupt == Interrupt::Update) {
			return true;
		}
		if(interrupt == Interrupt::Break || interrupt == Interrupt::Commutation) {
			return IsAdvancedTimer();
		}
		if(interrupt == Interrupt::CaptureCompare1 || interrupt == Interrupt::CaptureCompare2 || interrupt == Interrupt::CaptureCompare3 || interrupt == Interrupt::CaptureCompare4 || interrupt == Interrupt::Trigger) {
			return HasChannels();
		}
		return false;
	}


	uint32 CastInputSelection(InputSelection selection) {
		switch (selection) {
			case InputSelection::Direct:   return LL_TIM_ACTIVEINPUT_DIRECTTI;
			case InputSelection::Indirect: return LL_TIM_ACTIVEINPUT_INDIRECTTI;
			case InputSelection::TRC:      return LL_TIM_ACTIVEINPUT_TRC;
		}
		SystemAbort();
		return 0;
	}


	// Both edges are refused in InputCaptureInitialization() before any write, so this function never sees RisingFalling.
	uint32 CastInputPolarity(InputPolarity polarity) {
		switch (polarity) {
			case InputPolarity::Rising:  return LL_TIM_IC_POLARITY_RISING;
			case InputPolarity::Falling: return LL_TIM_IC_POLARITY_FALLING;
			case InputPolarity::RisingFalling: break;
		}
		SystemAbort();
		return 0;
	}


	// Converts a dead time to the DTG[7:0] value of RM0008 section 14.4.18 (TIMx_BDTR), rounded up to the next value the generator
	// can express. The clock tDTS is the timer kernel clock divided by CKD (section 14.4.1, CKD[1:0]). A dead time above the largest
	// value, DTG 255 at 1008 tDTS, returns false, and nothing is clamped. The four ranges of DTG[7:5] are: 0xx gives DTG x tDTS;
	// 10x gives (64 + DTG[5:0]) x 2 tDTS; 110 gives (32 + DTG[4:0]) x 8 tDTS; 111 gives (32 + DTG[4:0]) x 16 tDTS.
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


	// CKD[1:0] of CR1 (section 14.4.1): 00 is tDTS = tim_ker_ck, 01 is 2 x, 10 is 4 x. The reserved value 11 is read as 1.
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


	// The BDTR bits that the lock level in the register protects (RM0008 14.4.18, LOCK[1:0]). Level 1 protects DTG, BKE, BKP and AOE;
	// level 2 adds OSSI and OSSR; level 3 adds no BDTR bit. Once the lock level is set, the LOCK bits are protected as well. MOE is in
	// no level, so it is never in the mask.
	uint32 GetFrozenBits(uint32 word) const {
		uint32 level = (word & TIM_BDTR_LOCK) >> TIM_BDTR_LOCK_Pos;
		uint32 frozen = 0U;

		if(level >= 1U) {
			frozen |= TIM_BDTR_LOCK | TIM_BDTR_DTG | TIM_BDTR_BKE | TIM_BDTR_BKP | TIM_BDTR_AOE;
		}

		if(level >= 2U) {
			frozen |= TIM_BDTR_OSSI | TIM_BDTR_OSSR;
		}

		return frozen;
	}
};
