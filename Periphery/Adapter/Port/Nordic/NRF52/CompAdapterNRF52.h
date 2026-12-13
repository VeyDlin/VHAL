#pragma once
#include <Adapter/CompAdapter.h>
#include <nrf52/nrf52_erratas.h>
#include <Utilities/Time/Ticks.h>
#include <cstdint>


using AComp = class CompAdapterNRF52;


// Comparator on the nRF52840 COMP periphery: the input plus is one of the analog inputs AIN0 to AIN7, the input minus is an internal
// reference, the supply, or an external reference on an AIN. The output is the comparison of the two, read with GetOutputLevel().
//
// The option values are the port's own codes (the contract's options are IOption<uint32>):
//   InputPlus   0 to 7   AIN0 to AIN7. The pin of the AIN is the caller's: set it to input with the input buffer disconnected.
//   InputMinus  0 to 7   the external reference AIN0 to AIN7 (REFSEL ARef, EXTREFSEL); 0x10 Int1V2, 0x11 Int1V8, 0x12 Int2V4 (the
//                        internal references); 0x13 VDD (REFSEL VDD). The internal references need VDD of at least 1.7 V or the reference
//                        plus 0.2 V (MDK nrf52840_bitfields.h lines 2730 to 2733).
//   InputHysteresis 0 no hysteresis, 1 hysteresis of 50 mV (HYST, MDK lines 2784 to 2785).
//
// Trigger mode. Interrupt on the rising edge is the UP event (VIN+ above VIN-), on the falling edge the DOWN event, and on both the CROSS
// event. The event modes set no interrupt, and the events are left for the caller to read or route. The interrupt calls onInterrupt with
// the output level.
//
// Not supported. The output blanking (the nRF COMP has no blanking source) returns notSupported. The output polarity is inverted in
// software, in GetOutputLevel() and in the interrupt's level: the hardware output is not inverted.
//
// Errata. nrfx_comp.c has no errata check for this peripheral (grep of the driver for NRF_ERRATA_ finds none), so none is applied here.
//
// SoftDevice. The COMP is not one of the peripherals the SoftDevice reserves in the sense of sd_power_* or sd_flash_*; see the wiki page.
class CompAdapterNRF52 : public CompAdapter<NRF_COMP_Type> {
public:
	// The number of analog inputs of the plus side, and the external references of the minus side.
	static constexpr uint32 analogInputCount = 8U;

	// The wait of Enable() for READY. The comparator is ready within microseconds; the bound only stops a stuck peripheral.
	static constexpr uint32 readyTimeoutMs = 10U;

	// The option codes of the input minus that are internal or the supply. A code below analogInputCount is an external reference.
	static constexpr uint32 referenceInt1V2 = 0x10U;
	static constexpr uint32 referenceInt1V8 = 0x11U;
	static constexpr uint32 referenceInt2V4 = 0x12U;
	static constexpr uint32 referenceVdd = 0x13U;


	static inline constexpr InputPlusOption inputPlusAin0 { 0U };
	static inline constexpr InputPlusOption inputPlusAin1 { 1U };
	static inline constexpr InputPlusOption inputPlusAin2 { 2U };
	static inline constexpr InputPlusOption inputPlusAin3 { 3U };
	static inline constexpr InputPlusOption inputPlusAin4 { 4U };
	static inline constexpr InputPlusOption inputPlusAin5 { 5U };
	static inline constexpr InputPlusOption inputPlusAin6 { 6U };
	static inline constexpr InputPlusOption inputPlusAin7 { 7U };

	static inline constexpr InputMinusOption inputMinusInt1V2 { referenceInt1V2 };
	static inline constexpr InputMinusOption inputMinusInt1V8 { referenceInt1V8 };
	static inline constexpr InputMinusOption inputMinusInt2V4 { referenceInt2V4 };
	static inline constexpr InputMinusOption inputMinusVdd { referenceVdd };

	static inline constexpr InputHysteresisOption hysteresisNone { 0U };
	static inline constexpr InputHysteresisOption hysteresis50Mv { 1U };


private:
	bool invertOutput = false;


public:
	CompAdapterNRF52() : CompAdapter(NRF_COMP) {
	}


	~CompAdapterNRF52() {
		if(peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}


	// The output level as the comparator reports it, inverted when the output polarity is inverted. RESULT holds the level of the last
	// SAMPLE task, so the task is triggered first, as nrfx does (nrfy_comp_sample, nrfy_comp.h lines 183 to 190).
	virtual bool GetOutputLevel() override {
		compHandle->TASKS_SAMPLE = COMP_TASKS_SAMPLE_TASKS_SAMPLE_Trigger;
		__DSB();
		const bool above = compHandle->RESULT == COMP_RESULT_RESULT_Above;
		return invertOutput ? !above : above;
	}


	// Starts the comparator and waits for its READY event, up to readyTimeoutMs. Enable() is also run by SetParameters().
	virtual ResultStatus Enable() override {
		if(peripheryState == PeripheryState::notInitialized) {
			return ResultStatus::noInit;
		}

		compHandle->ENABLE = COMP_ENABLE_ENABLE_Enabled;
		compHandle->EVENTS_READY = 0U;
		compHandle->TASKS_START = COMP_TASKS_START_TASKS_START_Trigger;

		const uint32 startTick = System::GetTick32();
		while(compHandle->EVENTS_READY == 0U) {
			if(Ticks::Exceeded(System::GetTick32(), startTick, readyTimeoutMs)) {
				return ResultStatus::timeout;
			}
		}

		return ResultStatus::ok;
	}


	virtual ResultStatus Disable() override {
		if(peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		compHandle->INTENCLR = COMP_INTENCLR_CROSS_Msk | COMP_INTENCLR_UP_Msk | COMP_INTENCLR_DOWN_Msk | COMP_INTENCLR_READY_Msk;
		compHandle->TASKS_STOP = COMP_TASKS_STOP_TASKS_STOP_Trigger;
		compHandle->ENABLE = COMP_ENABLE_ENABLE_Disabled;
		return ResultStatus::ok;
	}


	virtual ResultStatus SetInputPlus(InputPlusOption inputPlus) override {
		if(peripheryState == PeripheryState::notInitialized) {
			return ResultStatus::noInit;
		}

		return WriteInputPlus(inputPlus);
	}


	// The reference of the minus side. The codes are in the comment at the top of the class.
	virtual ResultStatus SetInputMinus(InputMinusOption inputMinus) override {
		if(peripheryState == PeripheryState::notInitialized) {
			return ResultStatus::noInit;
		}

		return WriteInputMinus(inputMinus);
	}


	virtual ResultStatus SetInputHysteresis(InputHysteresisOption inputHysteresis) override {
		if(peripheryState == PeripheryState::notInitialized) {
			return ResultStatus::noInit;
		}

		return WriteInputHysteresis(inputHysteresis);
	}


	// Inverts the reported level in software. The comparator itself is not inverted.
	virtual ResultStatus SetOutputPolarity(OutputPolarity polarity) override {
		if(peripheryState == PeripheryState::notInitialized) {
			return ResultStatus::noInit;
		}

		invertOutput = polarity == OutputPolarity::Inverted;
		parameters.outputPolarity = polarity;
		return ResultStatus::ok;
	}


	// The COMP has no blanking source, so only the empty source (0) is accepted, and it is the default.
	virtual ResultStatus SetOutputBlankingSource(OutputBlankingSourceOption outputBlankingSource) override {
		if(peripheryState == PeripheryState::notInitialized) {
			return ResultStatus::noInit;
		}

		return outputBlankingSource.Get() == 0U ? ResultStatus::ok : ResultStatus::notSupported;
	}


	// Sets which events fire and whether they interrupt. The interrupt bits are written with INTENSET or cleared with INTENCLR.
	virtual ResultStatus SetTriggerMode(TriggerMode triggerMode) override {
		if(peripheryState == PeripheryState::notInitialized) {
			return ResultStatus::noInit;
		}

		return WriteTriggerMode(triggerMode);
	}


	// Reads the events and calls onInterrupt with the output level, for each event that fired.
	virtual inline void IrqHandler() override {
		if(compHandle->EVENTS_UP != 0U || compHandle->EVENTS_DOWN != 0U || compHandle->EVENTS_CROSS != 0U) {
			compHandle->EVENTS_UP = 0U;
			compHandle->EVENTS_DOWN = 0U;
			compHandle->EVENTS_CROSS = 0U;
			if(onInterrupt != nullptr) {
				onInterrupt(GetOutputLevel());
			}
		}
	}


	// Stops the comparator and turns it off. The pins are left as they are.
	virtual ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		Disable();
		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}


protected:
	// Writes every setting from the parameters. The writes go through the Write functions, not the public setters: the setters refuse
	// before the first SetParameters, and Initialization runs before the state is initialized.
	virtual ResultStatus Initialization() override {
		ResultStatus status = BeforeInitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		if(parameters.inputPlus.Get() >= analogInputCount) {
			return ResultStatus::invalidParameter;
		}

		compHandle->ENABLE = COMP_ENABLE_ENABLE_Disabled;
		compHandle->MODE = (COMP_MODE_MAIN_SE << COMP_MODE_MAIN_Pos) | (COMP_MODE_SP_Normal << COMP_MODE_SP_Pos);
		compHandle->INTENCLR = COMP_INTENCLR_CROSS_Msk | COMP_INTENCLR_UP_Msk | COMP_INTENCLR_DOWN_Msk | COMP_INTENCLR_READY_Msk;

		ResultStatus minusStatus = WriteInputMinus(parameters.inputMinus);
		if(minusStatus != ResultStatus::ok) {
			return minusStatus;
		}

		ResultStatus plusStatus = WriteInputPlus(parameters.inputPlus);
		if(plusStatus != ResultStatus::ok) {
			return plusStatus;
		}

		ResultStatus hysteresisStatus = WriteInputHysteresis(parameters.inputHysteresis);
		if(hysteresisStatus != ResultStatus::ok) {
			return hysteresisStatus;
		}

		invertOutput = parameters.outputPolarity == OutputPolarity::Inverted;
		ResultStatus triggerStatus = WriteTriggerMode(parameters.triggerMode);
		if(triggerStatus != ResultStatus::ok) {
			return triggerStatus;
		}

		return AfterInitialization();
	}


private:
	// The PSEL and EXTREFSEL values of the inputs, in the order of the option codes (MDK nrf52840_bitfields.h lines 2715 to 2722 and
	// 2742 to 2749).
	static constexpr uint32 inputPlusFields[] = {
		COMP_PSEL_PSEL_AnalogInput0, COMP_PSEL_PSEL_AnalogInput1, COMP_PSEL_PSEL_AnalogInput2, COMP_PSEL_PSEL_AnalogInput3,
		COMP_PSEL_PSEL_AnalogInput4, COMP_PSEL_PSEL_AnalogInput5, COMP_PSEL_PSEL_AnalogInput6, COMP_PSEL_PSEL_AnalogInput7
	};

	static constexpr uint32 externalReferenceFields[] = {
		COMP_EXTREFSEL_EXTREFSEL_AnalogReference0, COMP_EXTREFSEL_EXTREFSEL_AnalogReference1,
		COMP_EXTREFSEL_EXTREFSEL_AnalogReference2, COMP_EXTREFSEL_EXTREFSEL_AnalogReference3,
		COMP_EXTREFSEL_EXTREFSEL_AnalogReference4, COMP_EXTREFSEL_EXTREFSEL_AnalogReference5,
		COMP_EXTREFSEL_EXTREFSEL_AnalogReference6, COMP_EXTREFSEL_EXTREFSEL_AnalogReference7
	};


	ResultStatus WriteInputPlus(InputPlusOption inputPlus) {
		if(inputPlus.Get() >= analogInputCount) {
			return ResultStatus::invalidParameter;
		}

		parameters.inputPlus = inputPlus;
		compHandle->PSEL = inputPlusFields[inputPlus.Get()];
		return ResultStatus::ok;
	}


	ResultStatus WriteInputMinus(InputMinusOption inputMinus) {
		const uint32 code = inputMinus.Get();
		if(code < analogInputCount) {
			compHandle->REFSEL = COMP_REFSEL_REFSEL_ARef;
			compHandle->EXTREFSEL = externalReferenceFields[code];
		} else if(code == referenceInt1V2) {
			compHandle->REFSEL = COMP_REFSEL_REFSEL_Int1V2;
		} else if(code == referenceInt1V8) {
			compHandle->REFSEL = COMP_REFSEL_REFSEL_Int1V8;
		} else if(code == referenceInt2V4) {
			compHandle->REFSEL = COMP_REFSEL_REFSEL_Int2V4;
		} else if(code == referenceVdd) {
			compHandle->REFSEL = COMP_REFSEL_REFSEL_VDD;
		} else {
			return ResultStatus::invalidParameter;
		}

		parameters.inputMinus = inputMinus;
		return ResultStatus::ok;
	}


	ResultStatus WriteInputHysteresis(InputHysteresisOption inputHysteresis) {
		if(inputHysteresis.Get() > 1U) {
			return ResultStatus::invalidParameter;
		}

		parameters.inputHysteresis = inputHysteresis;
		compHandle->HYST = inputHysteresis.Get() == 0U ? COMP_HYST_HYST_NoHyst : COMP_HYST_HYST_Hyst50mV;
		return ResultStatus::ok;
	}


	ResultStatus WriteTriggerMode(TriggerMode triggerMode) {
		const uint8 flags = static_cast<uint8>(triggerMode);
		const bool interrupt = (flags & TriggerModeFlags::Interrupt) != 0;
		const bool rising = (flags & TriggerModeFlags::Rising) != 0;
		const bool falling = (flags & TriggerModeFlags::Falling) != 0;

		compHandle->INTENCLR = COMP_INTENCLR_CROSS_Msk | COMP_INTENCLR_UP_Msk | COMP_INTENCLR_DOWN_Msk;
		if(interrupt && rising && falling) {
			compHandle->INTENSET = COMP_INTENSET_CROSS_Msk;
		} else if(interrupt && rising) {
			compHandle->INTENSET = COMP_INTENSET_UP_Msk;
		} else if(interrupt && falling) {
			compHandle->INTENSET = COMP_INTENSET_DOWN_Msk;
		}

		parameters.triggerMode = triggerMode;
		return ResultStatus::ok;
	}
};
