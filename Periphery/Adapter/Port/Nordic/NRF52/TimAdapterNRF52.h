#pragma once
#include <Adapter/TimAdapter.h>
#include <Adapter/Port/Nordic/NRF52/ClockMathNRF52.h>
#include <nrf52840_peripherals.h>


using ATim = class TimAdapterNRF52;


// The TIMER of the nRF52840 as the timer part of TimAdapter: a 32-bit counter on the 16 MHz timer clock, divided by 2^PRESCALER, with
// compare channels that raise interrupts. The instance is a constructor argument: NRF_TIMER0 to NRF_TIMER4. The counter is 32 bits on
// every instance (TIMER0_MAX_SIZE to TIMER4_MAX_SIZE in nrf52840_peripherals.h). The instances have 4 compare channels (TIMER0, TIMER1,
// TIMER2) or 6 (TIMER3, TIMER4), from TIMERn_CC_NUM in the same file. An instance outside those five is given 0 channels, and
// SetParameters() then returns invalidParameter.
//
// Ownership. A BLE stack may own a TIMER (the SoftDevice and NimBLE use TIMER0 by default) and some PPI channels, so the adapter never
// picks an instance for the caller, and it does not touch a PPI channel. Give it an instance that the stack does not use.
//
// The clock. Parameters::prescaler is the PRESCALER register value, 0 to 9, not a divider: the timer clock is 16 MHz divided by
// 2^prescaler (nrf_timer.h, nrf_timer_prescaler_set: "Prescaler value is expressed as 2^prescaler_factor"). The contract's divide-by-
// (n + 1) does not fit a power-of-two register, so this is a deviation. ClockMathNRF52::TimerPrescalerFor() picks the value for a clock.
//
// The period and the channels. The contract's period is compare channel 0 on this port: SetPeriod() writes CC[0], and in the periodic mode
// the compare clears the counter, so the compare of channel 0 is the update event (CallUpdateEvent). The one-shot mode stops the counter at
// the same compare. Channels 1 to the last of the instance are plain compare channels: SetCompare() writes CC[n], and the compare event is
// onOutputCompareEvent(n).
//
// Not supported, and returned as notSupported where the contract returns a status:
//   - channel outputs: no TIMER channel drives a pin (the nRF has no output compare pin here); an output-enabled channel is refused;
//   - input capture from a pin: the capture is software only (GetCapture()), so any input capture configuration is refused;
//   - division other than 1 (the TIMER has no clock divider), a repetition counter, the output triggers, and DMA requests;
//   - break and dead-time, which the TIMER does not have.
// The contract's channel-state, division and compare-mode setters are void. They take no effect where the TIMER has nothing to set, as
// the comments on each method say.
//
// The timer's NVIC line is not enabled here: the BSP enables TIMERn_IRQn, as it does for the USB device.
//
//   TimAdapterNRF52 timer(NRF_TIMER1);
class TimAdapterNRF52 : public TimAdapter<NRF_TIMER_Type> {
public:
	// The counter modes. Periodic clears the counter at the period (channel 0) and calls the update event. OneShot stops the counter there.
	// Up and Down of the contract are not on this timer; these two take their place.
	struct Counter {
		static inline constexpr CounterOption Periodic { 0U };
		static inline constexpr CounterOption OneShot { 1U };
	};

	struct ClockDivision {
		static inline constexpr ClockDivisionOption D1 { 1U };
	};

	struct Channel {
		static inline constexpr ChannelOption C0 { 0U, 0U };
		static inline constexpr ChannelOption C1 { 1U, 0U };
		static inline constexpr ChannelOption C2 { 2U, 0U };
		static inline constexpr ChannelOption C3 { 3U, 0U };
		static inline constexpr ChannelOption C4 { 4U, 0U };
		static inline constexpr ChannelOption C5 { 5U, 0U };
	};

	// One interrupt per compare channel: the event of CC[n] (INTENSET COMPARE[n]).
	struct Interrupt {
		static inline constexpr InterruptOption Compare0 { 0U };
		static inline constexpr InterruptOption Compare1 { 1U };
		static inline constexpr InterruptOption Compare2 { 2U };
		static inline constexpr InterruptOption Compare3 { 3U };
		static inline constexpr InterruptOption Compare4 { 4U };
		static inline constexpr InterruptOption Compare5 { 5U };
	};


	// The largest PRESCALER the register takes.
	static constexpr uint32 maxPrescaler = ClockMathNRF52::timerPrescalerMax;


private:
	// The compare channels of the instance: 4 on TIMER0 to TIMER2, 6 on TIMER3 and TIMER4, 0 for any other pointer.
	static uint8 CompareChannelCountOf(const NRF_TIMER_Type* timer) {
		if (timer == NRF_TIMER0 || timer == NRF_TIMER1 || timer == NRF_TIMER2) {
			return 4U;
		}

		if (timer == NRF_TIMER3 || timer == NRF_TIMER4) {
			return 6U;
		}

		return 0U;
	}


	uint8 compareChannelCount = 0;


public:
	TimAdapterNRF52() = default;

	// The instance and its compare channel count. The clock is the 16 MHz timer clock of the nRF52840, and the counter is 32 bits.
	TimAdapterNRF52(NRF_TIMER_Type* timer) : TimAdapter(timer, ClockMathNRF52::timerBaseHz, Bitness::B32), compareChannelCount(CompareChannelCountOf(timer)) {
	}


	// Starts or stops the counter (TASKS_START, TASKS_STOP). Stopping keeps the count and the compare values.
	virtual inline void EnableCounter(bool enableTimerCounter) override {
		if (enableTimerCounter) {
			timHandle->TASKS_START = TIMER_TASKS_START_TASKS_START_Trigger;
		} else {
			timHandle->TASKS_STOP = TIMER_TASKS_STOP_TASKS_STOP_Trigger;
		}
	}


	// No channel has an output on this port, so there is no state to set. The call takes no effect.
	virtual inline void SetChannelsState(const std::initializer_list<EnableChannelParameters>&) override {
	}


	// The TIMER has no clock divider, so only ClockDivision::D1 (1) and 0 are accepted, and both mean the same. Any other value takes no effect, and the status of the
	// Initialization that follows reports notSupported for it.
	virtual inline void SetDivision(ClockDivisionOption) override {
	}


	// Stops and clears the counter, then writes PRESCALER. The counter is not restarted: call EnableCounter(true) after it. invalidParameter
	// for a value above 9.
	virtual inline ResultStatus SetPrescaler(uint32 prescaler) override {
		if (prescaler > maxPrescaler) {
			return ResultStatus::invalidParameter;
		}

		timHandle->TASKS_STOP = TIMER_TASKS_STOP_TASKS_STOP_Trigger;
		timHandle->PRESCALER = prescaler;
		timHandle->TASKS_CLEAR = TIMER_TASKS_CLEAR_TASKS_CLEAR_Trigger;
		return ResultStatus::ok;
	}


	// The period is compare channel 0 (CC[0]). It is the update event of the periodic mode, and the stop of the one-shot mode.
	virtual inline void SetPeriod(uint32 period) override {
		timHandle->CC[0] = period;
	}


	// Writes CC[channel]. Channel 0 is the period, so writing it changes the period too.
	virtual inline void SetCompare(ChannelOption channel, uint32 compare) override {
		timHandle->CC[GetChannelIndex(channel)] = compare;
	}


	// The TIMER has no output mode, so the call takes no effect.
	virtual inline void SetCompareMode(ChannelOption, OutputCompareOption) override {
	}


	// Captures the count into CC[channel] (TASKS_CAPTURE) and returns it. The capture overwrites a compare value of that channel.
	virtual inline uint32 GetCapture(ChannelOption channel) override {
		uint8 index = GetChannelIndex(channel);
		timHandle->TASKS_CAPTURE[index] = TIMER_TASKS_CAPTURE_TASKS_CAPTURE_Trigger;
		return timHandle->CC[index];
	}


	// The TIMER has no update event of its own. This clears the counter to zero (TASKS_CLEAR), which is how the counter is reloaded.
	virtual inline void GenerateUpdateEvent() override {
		timHandle->TASKS_CLEAR = TIMER_TASKS_CLEAR_TASKS_CLEAR_Trigger;
	}


	// Serves each compare channel whose interrupt is enabled. Channel 0 is the update event; the others are output-compare events. The
	// event is cleared before the callback runs.
	virtual inline void IrqHandler() override {
		for (uint8 index = 0; index < compareChannelCount; index++) {
			uint32 mask = CompareInterruptMask(index);
			if (timHandle->EVENTS_COMPARE[index] == 0U || (timHandle->INTENSET & mask) == 0U) {
				continue;
			}

			timHandle->EVENTS_COMPARE[index] = 0U;
			if (index == 0U) {
				CallUpdateEvent();
			} else {
				CallOutputCompareEvent(index);
			}
		}
	}


	// The TIMER has no clock divider: the division is 1.
	virtual uint16 GetClockDivision() override {
		return 1U;
	}


	// The compare channel of a Channel constant. The index must be below the channel count of the instance.
	virtual uint8 GetChannelIndex(ChannelOption channel) override {
		uint8 index = static_cast<uint8>(channel.Get<1>());
		if (index >= compareChannelCount) {
			SystemAbort();
		}

		return index;
	}


	// Stops the counter, disables every interrupt and shortcut, and clears the compare events. The CC registers keep their values.
	virtual ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		timHandle->TASKS_STOP = TIMER_TASKS_STOP_TASKS_STOP_Trigger;
		timHandle->INTENCLR = 0xFFFFFFFFU;
		timHandle->SHORTS = 0U;
		for (uint8 index = 0; index < compareChannelCount; index++) {
			timHandle->EVENTS_COMPARE[index] = 0U;
		}

		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}


protected:
	// The mode, the 32-bit width, the prescaler and the period, with the shortcut of the counter mode. The counter is left stopped and cleared.
	virtual ResultStatus Initialization() override {
		// A default-constructed division is 0, which is the same as D1: the TIMER has no divider, and both mean no division.
		if (parameters.division.Get() > ClockDivision::D1.Get()) {
			return ResultStatus::notSupported;
		}

		if (parameters.prescaler > maxPrescaler) {
			return ResultStatus::invalidParameter;
		}

		if (parameters.repetitionCounter != 0U || parameters.outputTrigger.Get() != 0U || parameters.outputTrigger2.Get() != 0U) {
			return ResultStatus::notSupported;
		}

		if (compareChannelCount == 0U) {
			return ResultStatus::invalidParameter;
		}

		ResultStatus status = BeforeInitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		timHandle->TASKS_STOP = TIMER_TASKS_STOP_TASKS_STOP_Trigger;
		timHandle->INTENCLR = 0xFFFFFFFFU;
		timHandle->MODE = TIMER_MODE_MODE_Timer;
		timHandle->BITMODE = TIMER_BITMODE_BITMODE_32Bit;
		timHandle->PRESCALER = parameters.prescaler;
		timHandle->CC[0] = parameters.period;

		// Periodic: COMPARE0 clears the counter. One-shot: COMPARE0 clears and stops it, so the next EnableCounter(true) runs one more
		// period from 0 (TIMER_SHORTS_COMPARE0_CLEAR_Pos is bit 0 and TIMER_SHORTS_COMPARE0_STOP_Pos is bit 8, nrf52840_bitfields.h lines
		// 15198 and 15234).
		uint32 shortcut = TIMER_SHORTS_COMPARE0_CLEAR_Enabled << TIMER_SHORTS_COMPARE0_CLEAR_Pos;
		if (parameters.mode.Get() == Counter::OneShot.Get()) {
			shortcut |= TIMER_SHORTS_COMPARE0_STOP_Enabled << TIMER_SHORTS_COMPARE0_STOP_Pos;
		}
		timHandle->SHORTS = shortcut;

		for (uint8 index = 0; index < compareChannelCount; index++) {
			timHandle->EVENTS_COMPARE[index] = 0U;
		}
		timHandle->TASKS_CLEAR = TIMER_TASKS_CLEAR_TASKS_CLEAR_Trigger;

		return AfterInitialization();
	}


	// Compare channels only: each entry writes its CC register. An output-enabled entry (a pin output) is notSupported.
	virtual ResultStatus OutputCompareInitialization(const std::initializer_list<OutputCompareParameters>& list) override {
		for (auto &entry : list) {
			if (entry.positive.state == State::Enable || entry.negative.state == State::Enable || entry.channelSelect != ChannelSelect::Positive) {
				return ResultStatus::notSupported;
			}
		}

		for (auto &entry : list) {
			timHandle->CC[GetChannelIndex(entry.channel)] = entry.compare;
		}

		return ResultStatus::ok;
	}


	// Input capture from a pin is not on this port. An empty list is accepted, and any entry is notSupported.
	virtual ResultStatus InputCaptureInitialization(const std::initializer_list<InputCaptureParameters>& list) override {
		if (list.size() != 0U) {
			return ResultStatus::notSupported;
		}

		return ResultStatus::ok;
	}


	// The interrupt of a compare channel. An index beyond the channel count is notSupported.
	virtual ResultStatus SetInterrupt(InterruptOption interrupt, bool enable) override {
		uint8 index = interrupt.Get();
		if (index >= compareChannelCount) {
			return ResultStatus::notSupported;
		}

		uint32 mask = CompareInterruptMask(index);
		if (enable) {
			timHandle->INTENSET = mask;
		} else {
			timHandle->INTENCLR = mask;
		}

		return ResultStatus::ok;
	}


private:
	// The INTEN bit of compare channel index: COMPARE0 is bit 16 and the others follow it (TIMER_INTENSET_COMPARE0_Pos to
	// TIMER_INTENSET_COMPARE5_Pos, nrf52840_bitfields.h lines 15243 to 15278).
	static uint32 CompareInterruptMask(uint8 index) {
		return 1U << (TIMER_INTENSET_COMPARE0_Pos + index);
	}
};
