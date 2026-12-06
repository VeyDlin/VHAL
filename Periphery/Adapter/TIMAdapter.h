#pragma once
#include "IAdapter.h"

#define VHAL_TIM_ADAPTER


template<typename HandleType>
class TIMAdapter: public IAdapter {
	static constexpr uint8 maxChannels = 8;

public:
	struct ClockDivisionOption : IOption<uint32> {
	    using IOption::IOption;
	};

	struct CounterOption : IOption<uint32> {
	    using IOption::IOption;
	};

	struct OutputCompareOption : IOption<uint32> {
	    using IOption::IOption;
	};

	struct OutputTriggerOption : IOption<uint32> {
	    using IOption::IOption;
	};

	struct OutputTriggerOption2 : IOption<uint32> {
	    using IOption::IOption;
	};

	struct ChannelOption : IOptionDouble<uint32> {
	    using IOptionDouble::IOptionDouble;
	};

	struct InterruptOption : IOption<uint8> {
	    using IOption::IOption;
	};

	struct DMARequestOption : IOption<uint8> {
	    using IOption::IOption;
	};

	struct InputPrescalerOption : IOption<uint32> {
	    using IOption::IOption;
	};

	struct InputFilterOption : IOption<uint32> {
	    using IOption::IOption;
	};

	struct InputRemappingOption : IOption<uint32> {
	    using IOption::IOption;
	};

	enum class State { Enable, Disable };
	enum class Polarity { Low, High };
	enum class IdleState { Low, High };
	enum class ChannelSelect { Positive, Negative, PositiveNegative, NoOutput };
	enum class ChannelEnableSelect { EnablePositive, EnableNegative, EnableAll, DisablePositive, DisableNegative, DisableAll };
	enum class Bitness { B16, B32 };

	enum class InputPolarity { Rising, Falling, RisingFalling };
	enum class InputSelection { Direct, Indirect, TRC };
	enum class BreakPolarity { Low, High };
	enum class LockLevel { Off, Level1, Level2, Level3 };

	struct Parameters {
		ClockDivisionOption division;
		uint16 prescaler = 0;
		uint32 period = 1;
		CounterOption mode;
		uint16 repetitionCounter = 0;
		OutputTriggerOption outputTrigger;
		OutputTriggerOption2 outputTrigger2;
		// TODO: MasterSlaveMode
	};

	struct OutputCompareParameters {
		ChannelOption channel;
		OutputCompareOption mode;
		uint32 compare = 0;
		ChannelSelect channelSelect = ChannelSelect::Positive;
		struct {
			Polarity polarity = Polarity::High;
			State state = State::Disable;
			IdleState idleState = IdleState::Low;
		} positive;
		struct {
			Polarity polarity = Polarity::High;
			State state = State::Disable;
			IdleState idleState = IdleState::Low;
		} negative;
	};

	struct InputCaptureParameters {
		ChannelOption channel;
		InputPrescalerOption prescaler;
		InputRemappingOption remapping;
		InputFilterOption filter;
		InputPolarity polarity = InputPolarity::Rising;
		InputSelection selection = InputSelection::Direct;
	};

	struct EncoderParameters {
		// TODO: [VHAL] [TIM] [ADAPTER] [ADD SUPPORT] EncoderParameters
	};

	struct HallSensorParameters {
		// TODO: [VHAL] [TIM] [ADAPTER] [ADD SUPPORT] HallSensorParameters
	};

	// Break and dead time belong to the timer, one BDTR register, so there is one set per timer and no channel.
	struct BreakAndDeadTimeParameters {
		uint32 deadTimeNs = 0;
		bool breakEnable = false;
		BreakPolarity breakPolarity = BreakPolarity::Low;
		uint8 breakFilter = 0;          // 0 to 15; nonzero is notSupported where the timer has no break filter
		bool break2Enable = false;      // notSupported where the timer has no break 2
		BreakPolarity break2Polarity = BreakPolarity::Low;
		uint8 break2Filter = 0;         // 0 to 15; nonzero is notSupported where the timer has no break 2
		LockLevel lockLevel = LockLevel::Off;
		bool automaticOutput = false;   // AOE
		bool offStateIdle = false;      // OSSI
		bool offStateRun = false;       // OSSR
		bool mainOutput = false;        // MOE: set at the end of the call when true
	};


	struct EnableChannelParameters {
		ChannelOption channel;
		ChannelEnableSelect channelSelect = ChannelEnableSelect::EnablePositive;
	};


protected:
	HandleType *timHandle;
	Parameters parameters;
	OutputCompareParameters outputCompareParameters[maxChannels];
	InputCaptureParameters inputCaptureParameters[maxChannels];
	BreakAndDeadTimeParameters breakAndDeadTimeParameters;

	uint32 inputBusClockHz = 0;
	Bitness bitness = Bitness::B16;


public:
	std::function<void(uint8 channel)> onInputCaptureEvent;
	std::function<void(uint8 channel)> onOutputCompareEvent;
	std::function<void()> onUpdateEvent;
	std::function<void()> onBreakInputEvent;
	std::function<void()> onBreak2InputEvent;
	std::function<void()> onTriggerDetectionEvent;
	std::function<void()> onCommutationEvent;


public:
	TIMAdapter() = default;
	TIMAdapter(HandleType *tim, uint32 busClockHz, Bitness bit = Bitness::B16): timHandle(tim), inputBusClockHz(busClockHz), bitness(bit) { }


	// Replaces onInputCaptureEvent while its interrupt may run. See "Changing a callback while its interrupt may run" in the wiki.
	void SetOnInputCaptureEvent(std::function<void(uint8 channel)> handler) {
		std::function<void(uint8 channel)> old;
		System::CriticalSection(true);
		old = std::move(onInputCaptureEvent);
		onInputCaptureEvent = std::move(handler);
		System::CriticalSection(false);
	}


	// Replaces onOutputCompareEvent while its interrupt may run. See "Changing a callback while its interrupt may run" in the wiki.
	void SetOnOutputCompareEvent(std::function<void(uint8 channel)> handler) {
		std::function<void(uint8 channel)> old;
		System::CriticalSection(true);
		old = std::move(onOutputCompareEvent);
		onOutputCompareEvent = std::move(handler);
		System::CriticalSection(false);
	}


	// Replaces onUpdateEvent while its interrupt may run. See "Changing a callback while its interrupt may run" in the wiki.
	void SetOnUpdateEvent(std::function<void()> handler) {
		std::function<void()> old;
		System::CriticalSection(true);
		old = std::move(onUpdateEvent);
		onUpdateEvent = std::move(handler);
		System::CriticalSection(false);
	}


	// Replaces onBreakInputEvent while its interrupt may run. See "Changing a callback while its interrupt may run" in the wiki.
	void SetOnBreakInputEvent(std::function<void()> handler) {
		std::function<void()> old;
		System::CriticalSection(true);
		old = std::move(onBreakInputEvent);
		onBreakInputEvent = std::move(handler);
		System::CriticalSection(false);
	}


	// Replaces onBreak2InputEvent while its interrupt may run. See "Changing a callback while its interrupt may run" in the wiki.
	void SetOnBreak2InputEvent(std::function<void()> handler) {
		std::function<void()> old;
		System::CriticalSection(true);
		old = std::move(onBreak2InputEvent);
		onBreak2InputEvent = std::move(handler);
		System::CriticalSection(false);
	}


	// Replaces onTriggerDetectionEvent while its interrupt may run. See "Changing a callback while its interrupt may run" in the wiki.
	void SetOnTriggerDetectionEvent(std::function<void()> handler) {
		std::function<void()> old;
		System::CriticalSection(true);
		old = std::move(onTriggerDetectionEvent);
		onTriggerDetectionEvent = std::move(handler);
		System::CriticalSection(false);
	}


	// Replaces onCommutationEvent while its interrupt may run. See "Changing a callback while its interrupt may run" in the wiki.
	void SetOnCommutationEvent(std::function<void()> handler) {
		std::function<void()> old;
		System::CriticalSection(true);
		old = std::move(onCommutationEvent);
		onCommutationEvent = std::move(handler);
		System::CriticalSection(false);
	}



	virtual ResultStatus SetParameters(Parameters val) {
		parameters = val;
		ResultStatus status = Initialization();
		if(status == ResultStatus::ok) {
			peripheryState = PeripheryState::initialized;
		}

		return status;
	}





	const Parameters& GetParameters() {
		return parameters;
	}


	const OutputCompareParameters& GetOutputCompareParameters(const ChannelOption channel) {
		return outputCompareParameters[GetChannelIndex(channel)];
	}


	const InputCaptureParameters& GetInputCaptureParameters(const ChannelOption channel) {
		return inputCaptureParameters[GetChannelIndex(channel)];
	}


	const BreakAndDeadTimeParameters& GetBreakAndDeadTimeParameters() {
		return breakAndDeadTimeParameters;
	}


	uint32 GetBusClockHz() {
		return inputBusClockHz;
	}


	virtual Bitness GetBitness() {
		return bitness;
	}




	// Each entry is stored at the index of its channel, so the getters read it back by channel whatever the list order.
	virtual ResultStatus ConfigOutputCompareParameters(const std::initializer_list<OutputCompareParameters>& list) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		for(auto &channel : list) {
			uint8 index = GetChannelIndex(channel.channel);
			SystemAssert(index < maxChannels);
			outputCompareParameters[index] = channel;
		}
	    return OutputCompareInitialization(list);
	}


	// Each entry is stored at the index of its channel, so the getters read it back by channel whatever the list order.
	virtual ResultStatus ConfigInputCaptureParameters(const std::initializer_list<InputCaptureParameters>& list) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		for(auto &channel : list) {
			uint8 index = GetChannelIndex(channel.channel);
			SystemAssert(index < maxChannels);
			inputCaptureParameters[index] = channel;
		}
	    return InputCaptureInitialization(list);
	}


	virtual ResultStatus ConfigBreakAndDeadTimeParameters(const BreakAndDeadTimeParameters& value) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if(value.breakFilter > 15 || value.break2Filter > 15) {
			return ResultStatus::invalidParameter;
		}

		if(static_cast<int>(value.lockLevel) > static_cast<int>(LockLevel::Level3)) {
			return ResultStatus::invalidParameter;
		}

		// Stored only once the port accepts it, so the getter never shows a refused set.
		ResultStatus status = BreakAndDeadTimeInitialization(value);
		if(status == ResultStatus::ok) {
			breakAndDeadTimeParameters = value;
		}
		return status;
	}



	virtual ResultStatus EnableInterrupt(const std::initializer_list<InterruptOption>& list) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		// TODO: [VHAL] [TIM] [ADAPTER] [ADD] Add save
		for(auto &channel : list) {
			auto status = SetInterrupt(channel, true);
			if(status != ResultStatus::ok) {
				return status;
			}
		}
		return ResultStatus::ok;
	}



	virtual ResultStatus DisableInterrupt(const std::initializer_list<InterruptOption>& list) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		// TODO: [VHAL] [TIM] [ADAPTER] [ADD] Add save
		for(auto &channel : list) {
			auto status = SetInterrupt(channel, false);
			if(status != ResultStatus::ok) {
				return status;
			}
		}
		return ResultStatus::ok;
	}



	virtual ResultStatus EnableDMARequest(const std::initializer_list<DMARequestOption>& list) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		for(auto &request : list) {
			auto status = SetDMARequest(request, true);
			if(status != ResultStatus::ok) {
				return status;
			}
		}
		return ResultStatus::ok;
	}



	virtual ResultStatus DisableDMARequest(const std::initializer_list<DMARequestOption>& list) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		for(auto &request : list) {
			auto status = SetDMARequest(request, false);
			if(status != ResultStatus::ok) {
				return status;
			}
		}
		return ResultStatus::ok;
	}


	virtual inline void EnableCounter(bool enableTimerCounter) = 0;
	virtual inline void SetChannelsState(const std::initializer_list<EnableChannelParameters>& list) = 0;

	virtual inline void SetDivision(ClockDivisionOption division) = 0;
	virtual inline ResultStatus SetPrescaler(uint32 prescaler) = 0;
	virtual inline void SetPeriod(uint32 period) = 0;
	virtual inline void SetCompare(ChannelOption channel, uint32 compare) = 0;
	virtual inline void SetCompareMode(ChannelOption channel, OutputCompareOption mode) = 0;
	virtual inline uint32 GetCapture(ChannelOption channel) = 0;
	virtual inline void GenerateUpdateEvent() = 0;

	virtual inline void IrqHandler() = 0;

	virtual uint16 GetClockDivision() = 0;

	virtual uint8 GetChannelIndex(ChannelOption channel) = 0;





protected:
	virtual ResultStatus Initialization() = 0;
	virtual ResultStatus OutputCompareInitialization(const std::initializer_list<OutputCompareParameters>& list) = 0;
	virtual ResultStatus InputCaptureInitialization(const std::initializer_list<InputCaptureParameters>& list) = 0;
	virtual ResultStatus SetInterrupt(InterruptOption interrupt, bool enable) = 0;

	// Ports without timer DMA request support keep the default
	virtual ResultStatus SetDMARequest(DMARequestOption, bool) {
		return ResultStatus::notSupported;
	}


	// Ports without break and dead-time support keep the default
	virtual ResultStatus BreakAndDeadTimeInitialization(const BreakAndDeadTimeParameters&) {
		return ResultStatus::notSupported;
	}


	virtual inline void CallInputCaptureEvent(uint8 channel) {
		if(onInputCaptureEvent != nullptr) {
			onInputCaptureEvent(channel);
		}
	}


	virtual inline void CallOutputCompareEvent(uint8 channel) {
		if(onOutputCompareEvent != nullptr) {
			onOutputCompareEvent(channel);
		}
	}


	virtual inline void CallUpdateEvent() {
		if(onUpdateEvent != nullptr) {
			onUpdateEvent();
		}
	}


	virtual inline void CallBreakInputEvent() {
		if(onBreakInputEvent != nullptr) {
			onBreakInputEvent();
		}
	}


	virtual inline void CallBreak2InputEvent() {
		if(onBreak2InputEvent != nullptr) {
			onBreak2InputEvent();
		}
	}


	virtual inline void CallTriggerDetectionEvent() {
		if(onTriggerDetectionEvent != nullptr) {
			onTriggerDetectionEvent();
		}
	}


	virtual inline void CallCommutationEvent() {
		if(onCommutationEvent != nullptr) {
			onCommutationEvent();
		}
	}

};















