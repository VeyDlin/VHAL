#pragma once
#include "IAdapter.h"

#define VHAL_COMP_ADAPTER


template<typename HandleType>
class COMPAdapter: public IAdapter {
public:
	struct TriggerModeFlags {
		constexpr static uint8 Interrupt 	= 0x01;
		constexpr static uint8 Event 		= 0x02;
		constexpr static uint8 Rising 		= 0x10;
		constexpr static uint8 Falling 		= 0x20;
	};

	enum class OutputPolarity { NotInverted, Inverted };

	enum class TriggerMode : uint8 {
	    None                   = 0,
	    InterruptRising        = TriggerModeFlags::Interrupt 	| TriggerModeFlags::Rising,
	    InterruptFalling       = TriggerModeFlags::Interrupt 	| TriggerModeFlags::Falling,
	    InterruptRisingFalling = TriggerModeFlags::Interrupt 	| TriggerModeFlags::Rising 		| TriggerModeFlags::Falling,
	    EventRising            = TriggerModeFlags::Event 		| TriggerModeFlags::Rising,
	    EventFalling           = TriggerModeFlags::Event 		| TriggerModeFlags::Falling,
	    EventRisingFalling     = TriggerModeFlags::Event 		| TriggerModeFlags::Rising 		| TriggerModeFlags::Falling
	};

    struct InputPlusOption : IOption<uint32> {
    	using IOption::IOption;
    };

    struct InputMinusOption : IOption<uint32> {
    	using IOption::IOption;
    };

    struct InputHysteresisOption : IOption<uint32> {
    	using IOption::IOption;
    };

    struct OutputBlankingSourceOption : IOption<uint32> {
    	using IOption::IOption;
    };


	struct Parameters {
    	InputPlusOption inputPlus;
    	InputMinusOption inputMinus;
    	InputHysteresisOption inputHysteresis;
    	OutputBlankingSourceOption outputBlankingSource;
		OutputPolarity outputPolarity = OutputPolarity::NotInverted;
    	TriggerMode triggerMode = TriggerMode::None;
	};


protected:
	HandleType* compHandle;
	Parameters parameters;


public:
	std::function<void(bool outputLevel)> onInterrupt;


public:
	COMPAdapter() = default;
	COMPAdapter(HandleType *comp):compHandle(comp) { }


	// Replaces onInterrupt while its interrupt may run. See "Changing a callback while its interrupt may run" in the wiki.
	void SetOnInterrupt(std::function<void(bool outputLevel)> handler) {
		std::function<void(bool outputLevel)> old;
		System::CriticalSection(true);
		old = std::move(onInterrupt);
		onInterrupt = std::move(handler);
		System::CriticalSection(false);
	}


	virtual inline void IrqHandler() = 0;


	// Returns the status of the initialization. The comparator is enabled in any case, as before, and the enable has its own status.
	virtual ResultStatus SetParameters(Parameters val) {
		parameters = val;
		ResultStatus initStatus = Initialization();
		if(initStatus == ResultStatus::ok) {
			peripheryState = PeripheryState::initialized;
		}

		ResultStatus enableStatus = Enable();
		return (initStatus != ResultStatus::ok) ? initStatus : enableStatus;
	}

	virtual bool GetOutputLevel() = 0;
	virtual ResultStatus Enable() = 0;
	virtual ResultStatus Disable() = 0;

	virtual ResultStatus SetInputPlus(InputPlusOption inputPlus) = 0;
	virtual ResultStatus SetInputMinus(InputMinusOption inputMinus) = 0;
	virtual ResultStatus SetInputHysteresis(InputHysteresisOption inputHysteresis) = 0;
	virtual ResultStatus SetOutputPolarity(OutputPolarity polarity) = 0;
	virtual ResultStatus SetOutputBlankingSource(OutputBlankingSourceOption outputBlankingSource) = 0;
	virtual ResultStatus SetTriggerMode(TriggerMode triggerMode) = 0;


protected:
	virtual ResultStatus Initialization() = 0;
};















