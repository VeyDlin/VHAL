#pragma once
#include <Adapter/COMPAdapter.h>


using ACOMP = class COMPAdapter001;

class COMPAdapter001 : public COMPAdapter<CMSDK_ANAC_TypeDef> {
public:
	// Comparator instance selection
	enum class Instance : uint8 { Comparator0 = 0, Comparator1 = 1 };

	// ENS001 VREF voltage options (3-bit, <6:4> in COMPx_CTRL)
	struct VRefVoltage {
		static inline constexpr InputMinusOption V0_3 { 0 };
		static inline constexpr InputMinusOption V0_6 { 1 };
		static inline constexpr InputMinusOption V0_9 { 2 };
		static inline constexpr InputMinusOption V1_2 { 3 };
		static inline constexpr InputMinusOption V1_5 { 4 };
		static inline constexpr InputMinusOption V1_8 { 5 };
		static inline constexpr InputMinusOption V2_1 { 6 };
		static inline constexpr InputMinusOption V2_4 { 7 };
	};

	// Negative input selection (<3:2> in COMPx_CTRL)
	struct NegativeInput {
		static inline constexpr InputMinusOption VIN0 { 0 };
		static inline constexpr InputMinusOption VIN1 { 1 };
		static inline constexpr InputMinusOption VREF { 2 };
	};

	// Positive input selection (<1> in COMPx_CTRL): 0=VIP0, 1=VIP1
	struct PositiveInput {
		static inline constexpr InputPlusOption VIP0 { 0 };
		static inline constexpr InputPlusOption VIP1 { 1 };
	};


	COMPAdapter001() = default;
	COMPAdapter001(CMSDK_ANAC_TypeDef *anac, Instance inst)
		: COMPAdapter(anac), instance(inst) {}


	virtual ~COMPAdapter001() {
		if(peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}



	// Turns the comparator off: the enable bit and the input and VREF selections of its own COMPx_CTRL are cleared (bits <6:0>).
	// COMP_REF_EN (bit 7 of COMP0_CTRL) is shared by both comparators, and the output level (bit 8) is read-only, so both keep
	// their values. The device header names no reset bit for the block. The clock gate stays on, because the BSP owns the clock.
	virtual ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		GetCtrlReg() &= ~0x7Fu;

		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}



	// The device header defines no interrupt-enable field for COMPx_CTRL, so a software flag gates the callback. The flag
	// is set only for an accepted interrupt trigger mode (see SetTriggerMode). SetTriggerMode accepts only None, so the
	// flag stays false and the callback does not run on this port.
	void IrqHandler() override {
		if (!interruptEnabled) {
			return;
		}

		if (onInterrupt) {
			onInterrupt(GetOutputLevel());
		}
	}

	bool GetOutputLevel() override {
		return (GetCtrlReg() >> 8) & 0x01;
	}

	ResultStatus Enable() override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		GetCtrlReg() |= 0x01;
		return ResultStatus::ok;
	}

	ResultStatus Disable() override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		GetCtrlReg() &= ~0x01u;
		return ResultStatus::ok;
	}

	ResultStatus SetInputPlus(InputPlusOption inputPlus) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		auto &ctrl = GetCtrlReg();
		ctrl &= ~(0x01u << 1);
		ctrl |= (inputPlus.Get() & 0x01) << 1;
		parameters.inputPlus = inputPlus;
		return ResultStatus::ok;
	}

	ResultStatus SetInputMinus(InputMinusOption inputMinus) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		auto &ctrl = GetCtrlReg();
		ctrl &= ~(0x03u << 2);
		ctrl |= (inputMinus.Get() & 0x03) << 2;
		parameters.inputMinus = inputMinus;
		return ResultStatus::ok;
	}

	ResultStatus SetInputHysteresis(InputHysteresisOption) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		// ENS001 comparators do not support hysteresis
		return ResultStatus::notSupported;
	}

	ResultStatus SetOutputPolarity(OutputPolarity polarity) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		// ENS001 comparators do not support output polarity inversion
		parameters.outputPolarity = polarity;
		return (polarity == OutputPolarity::NotInverted) ? ResultStatus::ok : ResultStatus::notSupported;
	}

	ResultStatus SetOutputBlankingSource(OutputBlankingSourceOption) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		// ENS001 comparators do not support blanking
		return ResultStatus::notSupported;
	}

	ResultStatus SetTriggerMode(TriggerMode triggerMode) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		// ENS001 comparators do not have EXTI trigger support, so only None is accepted. The interrupt flag follows the
		// accepted mode: it is set only for an accepted interrupt mode, and cleared by None.
		parameters.triggerMode = triggerMode;
		bool accepted = (triggerMode == TriggerMode::None);
		interruptEnabled = accepted && IsInterruptTrigger(triggerMode);
		return accepted ? ResultStatus::ok : ResultStatus::notSupported;
	}

	// ENS001-specific: set VREF voltage (<6:4> in COMPx_CTRL)
	void SetVRefVoltage(uint8 vrefSel) {
		vrefVoltage = vrefSel & 0x07;

		auto &ctrl = GetCtrlReg();
		ctrl &= ~(0x07u << 4);
		ctrl |= (static_cast<uint32>(vrefVoltage)) << 4;

		// Enable shared VREF when using internal reference
		compHandle->COMP0_CTRL |= (1u << 7); // COMP_REF_EN (shared by both comparators)
	}


protected:
	ResultStatus Initialization() override {
		auto status = BeforeInitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		auto &ctrl = GetCtrlReg();
		ctrl = 0; // Reset

		ctrl |= (parameters.inputPlus.Get() & 0x01) << 1;   // Positive input <1>
		ctrl |= (parameters.inputMinus.Get() & 0x03) << 2;   // Negative input <3:2>

		// If VREF is selected as negative input, set voltage and enable COMP_REF_EN
		if (parameters.inputMinus == NegativeInput::VREF) {
			ctrl |= (static_cast<uint32>(vrefVoltage) & 0x07) << 4; // VREF voltage <6:4>
			compHandle->COMP0_CTRL |= (1u << 7); // COMP_REF_EN (shared by both comparators)
		}

		return AfterInitialization();
	}


private:
	Instance instance = Instance::Comparator0;
	uint8 vrefVoltage = 0; // VREF voltage selection <6:4>, default 0 = 0.3V
	bool interruptEnabled = false;

	static constexpr bool IsInterruptTrigger(TriggerMode triggerMode) {
		return (static_cast<uint8>(triggerMode) & TriggerModeFlags::Interrupt) != 0;
	}

	volatile uint32 &GetCtrlReg() {
		return (instance == Instance::Comparator0)
			? compHandle->COMP0_CTRL
			: compHandle->COMP1_CTRL;
	}

	uint32 GetCtrlReg() const {
		return (instance == Instance::Comparator0)
			? compHandle->COMP0_CTRL
			: compHandle->COMP1_CTRL;
	}
};
