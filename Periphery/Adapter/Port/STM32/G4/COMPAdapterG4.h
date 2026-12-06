#pragma once
#include <Adapter/COMPAdapter.h>


// COMP (comparator) adapter for STM32G4 (RM0440, COMP chapter). COMP1 to COMP3 exist on STM32G411; COMP1 to COMP4 exist
// on the other G4 chips whose CMSIS header defines COMP4. COMP5 to COMP7 exist only on STM32G473, G474, G483, G484 and
// G414. The EXTI line of each comparator is taken from the chip family, so the adapter needs no per-chip table of its own.
//
// The BSP must do the following before the first Initialization():
//   - Enable the SYSCFG bus clock (RCC APB2ENR.SYSCFGEN, LL_APB2_GRP1_PERIPH_SYSCFG). The comparator registers sit in the
//     SYSCFG block, and register writes are dropped while the clock is off. While it is off, Initialization() and
//     Enable() return notReady.
//   - Route the comparator NVIC vectors to IrqHandler() of every comparator adapter that shares a vector:
//       G431, G441, G471, G491, G4A1: COMP1_2_3_IRQn (64) and COMP4_IRQn (65)
//       G411:                         COMP1_2_3_IRQn (64) only. COMP4_IRQn (65) is in its vector table, but G411 has no COMP4 instance
//       G473, G474, G483, G484, G414: COMP1_2_3_IRQn (64), COMP4_5_6_IRQn (65) and COMP7_IRQn (66)
//     Each IrqHandler() serves only the EXTI line of its own comparator and clears only that flag, so a vector shared by
//     several comparators is safe when the same handler is called for each of them. The adapter never touches NVIC.


using ACOMP = class COMPAdapterG4;


class COMPAdapterG4: public COMPAdapter<COMP_TypeDef> {
public:
	struct InputPlus {
		static inline constexpr InputPlusOption IO1        		{ LL_COMP_INPUT_PLUS_IO1 };
		static inline constexpr InputPlusOption IO2        		{ LL_COMP_INPUT_PLUS_IO2 };
	};

	struct InputMinus {
	    static inline constexpr InputMinusOption VRefInt1_4     { LL_COMP_INPUT_MINUS_1_4VREFINT };
	    static inline constexpr InputMinusOption VRefInt1_2     { LL_COMP_INPUT_MINUS_1_2VREFINT };
	    static inline constexpr InputMinusOption VRefInt3_4     { LL_COMP_INPUT_MINUS_3_4VREFINT };
	    static inline constexpr InputMinusOption VRefInt        { LL_COMP_INPUT_MINUS_VREFINT };
	    static inline constexpr InputMinusOption DAC1Channel1   { LL_COMP_INPUT_MINUS_DAC1_CH1 };
	    static inline constexpr InputMinusOption DAC1Channel2   { LL_COMP_INPUT_MINUS_DAC1_CH2 };
	    static inline constexpr InputMinusOption DAC2Channel1   { LL_COMP_INPUT_MINUS_DAC2_CH1 };
	    static inline constexpr InputMinusOption DAC3Channel1   { LL_COMP_INPUT_MINUS_DAC3_CH1 };
	    static inline constexpr InputMinusOption DAC3Channel2   { LL_COMP_INPUT_MINUS_DAC3_CH2 };
	    static inline constexpr InputMinusOption DAC4Channel1   { LL_COMP_INPUT_MINUS_DAC4_CH1 };
	    static inline constexpr InputMinusOption DAC4Channel2   { LL_COMP_INPUT_MINUS_DAC4_CH2 };
	    static inline constexpr InputMinusOption IO1            { LL_COMP_INPUT_MINUS_IO1 };
	    static inline constexpr InputMinusOption IO2            { LL_COMP_INPUT_MINUS_IO2 };
	};

	struct InputHysteresis {
	   static inline constexpr InputHysteresisOption None      	{ LL_COMP_HYSTERESIS_NONE };
	   static inline constexpr InputHysteresisOption mV10      	{ LL_COMP_HYSTERESIS_10MV };
	   static inline constexpr InputHysteresisOption mV20      	{ LL_COMP_HYSTERESIS_20MV };
	   static inline constexpr InputHysteresisOption mV30      	{ LL_COMP_HYSTERESIS_30MV };
	   static inline constexpr InputHysteresisOption mV40      	{ LL_COMP_HYSTERESIS_40MV };
	   static inline constexpr InputHysteresisOption mV50      	{ LL_COMP_HYSTERESIS_50MV };
	   static inline constexpr InputHysteresisOption mV60      	{ LL_COMP_HYSTERESIS_60MV };
	   static inline constexpr InputHysteresisOption mV70      	{ LL_COMP_HYSTERESIS_70MV };
	   static inline constexpr InputHysteresisOption Low       	{ LL_COMP_HYSTERESIS_LOW };
	   static inline constexpr InputHysteresisOption Medium    	{ LL_COMP_HYSTERESIS_MEDIUM };
	   static inline constexpr InputHysteresisOption High      	{ LL_COMP_HYSTERESIS_HIGH };
	};

	struct OutputBlankingSource {
	    static inline constexpr OutputBlankingSourceOption None         { LL_COMP_BLANKINGSRC_NONE };

	    // COMP1 specific sources
	    static inline constexpr OutputBlankingSourceOption Timer1OutputCompare5Comp1  { LL_COMP_BLANKINGSRC_TIM1_OC5_COMP1 };
	    static inline constexpr OutputBlankingSourceOption Timer2OutputCompare3Comp1  { LL_COMP_BLANKINGSRC_TIM2_OC3_COMP1 };
	    static inline constexpr OutputBlankingSourceOption Timer3OutputCompare3Comp1  { LL_COMP_BLANKINGSRC_TIM3_OC3_COMP1 };
	    static inline constexpr OutputBlankingSourceOption Timer8OutputCompare5Comp1  { LL_COMP_BLANKINGSRC_TIM8_OC5_COMP1 };

	    // COMP2 specific sources
	    static inline constexpr OutputBlankingSourceOption Timer1OutputCompare5Comp2  { LL_COMP_BLANKINGSRC_TIM1_OC5_COMP2 };
	    static inline constexpr OutputBlankingSourceOption Timer2OutputCompare3Comp2  { LL_COMP_BLANKINGSRC_TIM2_OC3_COMP2 };
	    static inline constexpr OutputBlankingSourceOption Timer3OutputCompare3Comp2  { LL_COMP_BLANKINGSRC_TIM3_OC3_COMP2 };
	    static inline constexpr OutputBlankingSourceOption Timer8OutputCompare5Comp2  { LL_COMP_BLANKINGSRC_TIM8_OC5_COMP2 };

	    // COMP3 specific sources
	    static inline constexpr OutputBlankingSourceOption Timer1OutputCompare5Comp3  { LL_COMP_BLANKINGSRC_TIM1_OC5_COMP3 };
	    static inline constexpr OutputBlankingSourceOption Timer2OutputCompare4Comp3  { LL_COMP_BLANKINGSRC_TIM2_OC4_COMP3 };
	    static inline constexpr OutputBlankingSourceOption Timer3OutputCompare3Comp3  { LL_COMP_BLANKINGSRC_TIM3_OC3_COMP3 };
	    static inline constexpr OutputBlankingSourceOption Timer8OutputCompare5Comp3  { LL_COMP_BLANKINGSRC_TIM8_OC5_COMP3 };

	    // COMP4 specific sources
	    static inline constexpr OutputBlankingSourceOption Timer1OutputCompare5Comp4  { LL_COMP_BLANKINGSRC_TIM1_OC5_COMP4 };
	    static inline constexpr OutputBlankingSourceOption Timer3OutputCompare4Comp4  { LL_COMP_BLANKINGSRC_TIM3_OC4_COMP4 };
	    static inline constexpr OutputBlankingSourceOption Timer8OutputCompare5Comp4  { LL_COMP_BLANKINGSRC_TIM8_OC5_COMP4 };
	    static inline constexpr OutputBlankingSourceOption Timer15OutputCompare1Comp4 { LL_COMP_BLANKINGSRC_TIM15_OC1_COMP4 };

	    // COMP5 specific sources
	    static inline constexpr OutputBlankingSourceOption Timer1OutputCompare5Comp5  { LL_COMP_BLANKINGSRC_TIM1_OC5_COMP5 };
	    static inline constexpr OutputBlankingSourceOption Timer2OutputCompare3Comp5  { LL_COMP_BLANKINGSRC_TIM2_OC3_COMP5 };
	    static inline constexpr OutputBlankingSourceOption Timer3OutputCompare3Comp5  { LL_COMP_BLANKINGSRC_TIM3_OC3_COMP5 };
	    static inline constexpr OutputBlankingSourceOption Timer8OutputCompare5Comp5  { LL_COMP_BLANKINGSRC_TIM8_OC5_COMP5 };

	    // COMP6 specific sources
	    static inline constexpr OutputBlankingSourceOption Timer1OutputCompare5Comp6  { LL_COMP_BLANKINGSRC_TIM1_OC5_COMP6 };
	    static inline constexpr OutputBlankingSourceOption Timer2OutputCompare4Comp6  { LL_COMP_BLANKINGSRC_TIM2_OC4_COMP6 };
	    static inline constexpr OutputBlankingSourceOption Timer8OutputCompare5Comp6  { LL_COMP_BLANKINGSRC_TIM8_OC5_COMP6 };
	    static inline constexpr OutputBlankingSourceOption Timer15OutputCompare2Comp6 { LL_COMP_BLANKINGSRC_TIM15_OC2_COMP6 };

	    // COMP7 specific sources
	    static inline constexpr OutputBlankingSourceOption Timer1OutputCompare5Comp7  { LL_COMP_BLANKINGSRC_TIM1_OC5_COMP7 };
	    static inline constexpr OutputBlankingSourceOption Timer3OutputCompare3Comp7  { LL_COMP_BLANKINGSRC_TIM3_OC3_COMP7 };
	    static inline constexpr OutputBlankingSourceOption Timer8OutputCompare5Comp7  { LL_COMP_BLANKINGSRC_TIM8_OC5_COMP7 };
	    static inline constexpr OutputBlankingSourceOption Timer15OutputCompare2Comp7 { LL_COMP_BLANKINGSRC_TIM15_OC2_COMP7 };

	    // Common to all COMP instances
	    static inline constexpr OutputBlankingSourceOption Timer20OutputCompare5     { LL_COMP_BLANKINGSRC_TIM20_OC5 };
	    static inline constexpr OutputBlankingSourceOption Timer15OutputCompare1     { LL_COMP_BLANKINGSRC_TIM15_OC1 };
	    static inline constexpr OutputBlankingSourceOption Timer4OutputCompare3      { LL_COMP_BLANKINGSRC_TIM4_OC3 };
	};


public:
	COMPAdapterG4() = default;


	COMPAdapterG4(COMP_TypeDef *comp):COMPAdapter(comp) { }


	virtual ~COMPAdapterG4() {
		if(peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}


	virtual inline void IrqHandler() override {
	    uint32 line = GetExtiLine(compHandle);
	    uint8 flag = 0;

		// An instance without an EXTI line (see GetExtiLine) has no flag to test. Without this return the flag read
		// below would use line 0, which reads as active on every call, and onInterrupt would fire for no event.
		if (line == 0) {
			return;
		}

		#if defined(COMP7)
			if ((compHandle == COMP6) || (compHandle == COMP7)) {
				if (LL_EXTI_IsActiveFlag_32_63(line) != 0) {
					flag = 2;
				}
			} else {
				if (LL_EXTI_IsActiveFlag_0_31(line) != 0) {
					flag = 1;
				}
			}
		#else
			if (LL_EXTI_IsActiveFlag_0_31(line) != 0) {
				flag = 1;
			}
		#endif

	    if (flag != 0) {
			#if defined(COMP7)
				if (flag == 2) {
					LL_EXTI_ClearFlag_32_63(line);
				} else {
					LL_EXTI_ClearFlag_0_31(line);
				}
			#else
				LL_EXTI_ClearFlag_0_31(line);
			#endif
			if (onInterrupt) {
				onInterrupt(GetOutputLevel());
			}
	    }
	}


	virtual bool GetOutputLevel() override {
		return LL_COMP_ReadOutputLevel(compHandle) == LL_COMP_OUTPUT_LEVEL_HIGH;
	};


	virtual ResultStatus Enable() override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		// Without the SYSCFG clock the comparator register writes are dropped. Report it instead of returning ok.
		if (!LL_APB2_GRP1_IsEnabledClock(LL_APB2_GRP1_PERIPH_SYSCFG)) {
			return ResultStatus::notReady;
		}

		if (LL_COMP_IsEnabled(compHandle)) {
			return ResultStatus::ok;
		}

		LL_COMP_Enable(compHandle);

	    if (
	    	parameters.inputMinus == InputMinus::VRefInt 	||
			parameters.inputMinus == InputMinus::VRefInt1_2 ||
			parameters.inputMinus == InputMinus::VRefInt1_4 ||
			parameters.inputMinus == InputMinus::VRefInt3_4
		) {
	        System::DelayUs(LL_COMP_DELAY_VOLTAGE_SCALER_STAB_US);
	    } else {
	        System::DelayUs(LL_COMP_DELAY_STARTUP_US);
	    }

		return ResultStatus::ok;
	}


	virtual ResultStatus Disable() override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (LL_COMP_IsEnabled(compHandle)) {
			LL_COMP_Disable(compHandle);
		}
		return ResultStatus::ok;
	}


	virtual ResultStatus SetInputPlus(InputPlusOption inputPlus) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		LL_COMP_SetInputPlus(compHandle, inputPlus.Get());
		parameters.inputPlus = inputPlus;
		return ResultStatus::ok;
	}


	virtual ResultStatus SetInputMinus(InputMinusOption inputMinus) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

	    LL_COMP_SetInputMinus(compHandle, inputMinus.Get());
	    parameters.inputMinus = inputMinus;
	    return ResultStatus::ok;
	}


	virtual ResultStatus SetInputHysteresis(InputHysteresisOption inputHysteresis) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

	    LL_COMP_SetInputHysteresis(compHandle, inputHysteresis.Get());
	    parameters.inputHysteresis = inputHysteresis;
	    return ResultStatus::ok;
	}


	virtual ResultStatus SetOutputPolarity(OutputPolarity polarity) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

	    LL_COMP_SetOutputPolarity(compHandle, CastOutputPolarity());
	    parameters.outputPolarity = polarity;
	    return ResultStatus::ok;
	}


	virtual ResultStatus SetOutputBlankingSource(OutputBlankingSourceOption outputBlankingSource) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

	    LL_COMP_SetOutputBlankingSource(compHandle, outputBlankingSource.Get());
	    parameters.outputBlankingSource = outputBlankingSource;
	    return ResultStatus::ok;
	}


	// Turns the comparator off and resets it with LL_COMP_DeInit(). That call refuses while the comparator is locked: the call then
	// returns error, and the state and the registers stay as they were. The reset disables the comparator, so the EXTI line is
	// masked only after it, when no event can come from the comparator any more.
	virtual ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		if(LL_COMP_DeInit(compHandle) != ErrorStatus::SUCCESS) {
			return ResultStatus::error;
		}

		DisableExtiInterrupt();
		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}



	virtual ResultStatus SetTriggerMode(TriggerMode triggerMode) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return ApplyTriggerMode(triggerMode);
	}



private:
	// Masks the interrupt and the event of this comparator's EXTI line. Each comparator has a line of its own, so no other user of a
	// line is touched.
	void DisableExtiInterrupt() {
		uint32 extiLine = GetExtiLine(compHandle);
		if (extiLine == 0) {
			return;
		}

		#if defined(COMP7)
			if ((compHandle == COMP6) || (compHandle == COMP7)) {
				LL_EXTI_DisableIT_32_63(extiLine);
				LL_EXTI_DisableEvent_32_63(extiLine);
			} else {
				LL_EXTI_DisableIT_0_31(extiLine);
				LL_EXTI_DisableEvent_0_31(extiLine);
			}
		#else
			LL_EXTI_DisableIT_0_31(extiLine);
			LL_EXTI_DisableEvent_0_31(extiLine);
		#endif
	}


	// Sets the EXTI enables and triggers of this comparator. Initialization() calls it before the state is initialized, so the state
	// check stays in SetTriggerMode() and this function has none.
	ResultStatus ApplyTriggerMode(TriggerMode triggerMode) {
		uint32 extiLine = GetExtiLine(compHandle);

		if (triggerMode != TriggerMode::None) {
		    const uint8 triggerFlags = static_cast<uint8>(triggerMode);

		    if (triggerFlags & TriggerModeFlags::Rising) {
		        #if defined(COMP7)
		            if ((compHandle == COMP6) || (compHandle == COMP7)) {
		                LL_EXTI_EnableRisingTrig_32_63(extiLine);
		            } else {
		                LL_EXTI_EnableRisingTrig_0_31(extiLine);
		            }
		        #else
		            LL_EXTI_EnableRisingTrig_0_31(extiLine);
		        #endif
		    } else {
		        #if defined(COMP7)
		            if ((compHandle == COMP6) || (compHandle == COMP7)) {
		                LL_EXTI_DisableRisingTrig_32_63(extiLine);
		            } else {
		                LL_EXTI_DisableRisingTrig_0_31(extiLine);
		            }
		        #else
		            LL_EXTI_DisableRisingTrig_0_31(extiLine);
		        #endif
		    }

		    if (triggerFlags & TriggerModeFlags::Falling) {
		        #if defined(COMP7)
		            if ((compHandle == COMP6) || (compHandle == COMP7)) {
		                LL_EXTI_EnableFallingTrig_32_63(extiLine);
		            } else {
		                LL_EXTI_EnableFallingTrig_0_31(extiLine);
		            }
		        #else
		            LL_EXTI_EnableFallingTrig_0_31(extiLine);
		        #endif
		    } else {
		        #if defined(COMP7)
		            if ((compHandle == COMP6) || (compHandle == COMP7)) {
		                LL_EXTI_DisableFallingTrig_32_63(extiLine);
		            } else {
		                LL_EXTI_DisableFallingTrig_0_31(extiLine);
		            }
		        #else
		            LL_EXTI_DisableFallingTrig_0_31(extiLine);
		        #endif
		    }

		    #if defined(COMP7)
		        if ((compHandle == COMP6) || (compHandle == COMP7)) {
		            LL_EXTI_ClearFlag_32_63(extiLine);
		        } else {
		            LL_EXTI_ClearFlag_0_31(extiLine);
		        }
		    #else
		        LL_EXTI_ClearFlag_0_31(extiLine);
		    #endif

		    if (triggerFlags & TriggerModeFlags::Event) {
		        #if defined(COMP7)
		            if ((compHandle == COMP6) || (compHandle == COMP7)) {
		                LL_EXTI_EnableEvent_32_63(extiLine);
		            } else {
		                LL_EXTI_EnableEvent_0_31(extiLine);
		            }
		        #else
		            LL_EXTI_EnableEvent_0_31(extiLine);
		        #endif
		    } else {
		        #if defined(COMP7)
		            if ((compHandle == COMP6) || (compHandle == COMP7)) {
		                LL_EXTI_DisableEvent_32_63(extiLine);
		            } else {
		                LL_EXTI_DisableEvent_0_31(extiLine);
		            }
		        #else
		            LL_EXTI_DisableEvent_0_31(extiLine);
		        #endif
		    }

		    if (triggerFlags & TriggerModeFlags::Interrupt) {
		        #if defined(COMP7)
		            if ((compHandle == COMP6) || (compHandle == COMP7)) {
		                LL_EXTI_EnableIT_32_63(extiLine);
		            } else {
		                LL_EXTI_EnableIT_0_31(extiLine);
		            }
		        #else
		            LL_EXTI_EnableIT_0_31(extiLine);
		        #endif
		    } else {
		        #if defined(COMP7)
		            if ((compHandle == COMP6) || (compHandle == COMP7)) {
		                LL_EXTI_DisableIT_32_63(extiLine);
		            } else {
		                LL_EXTI_DisableIT_0_31(extiLine);
		            }
		        #else
		            LL_EXTI_DisableIT_0_31(extiLine);
		        #endif
		    }
		} else {
		    #if defined(COMP7)
		        if ((compHandle == COMP6) || (compHandle == COMP7)) {
		            LL_EXTI_DisableEvent_32_63(extiLine);
		        } else {
		            LL_EXTI_DisableEvent_0_31(extiLine);
		        }
		    #else
		        LL_EXTI_DisableEvent_0_31(extiLine);
		    #endif

		    #if defined(COMP7)
		        if ((compHandle == COMP6) || (compHandle == COMP7)) {
		            LL_EXTI_DisableIT_32_63(extiLine);
		        } else {
		            LL_EXTI_DisableIT_0_31(extiLine);
		        }
		    #else
		        LL_EXTI_DisableIT_0_31(extiLine);
		    #endif
		}

		parameters.triggerMode = triggerMode;

		return ResultStatus::ok;
	}


protected:
	virtual ResultStatus Initialization() override {
		// Checked before BeforeInitialization(): the hook must not run while the registers are not clocked.
		if (!LL_APB2_GRP1_IsEnabledClock(LL_APB2_GRP1_PERIPH_SYSCFG)) {
			return ResultStatus::notReady;
		}

		auto status = BeforeInitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		LL_COMP_InitTypeDef init = {
			.InputPlus = parameters.inputPlus.Get(),
			.InputMinus = parameters.inputMinus.Get(),
			.InputHysteresis = parameters.inputHysteresis.Get(),
			.OutputPolarity = CastOutputPolarity(),
			.OutputBlankingSource = parameters.outputBlankingSource.Get()
		};

		// The init call stays outside SystemAssert so that it runs in every build configuration.
		ErrorStatus initStatus = LL_COMP_Init(compHandle, &init);
		SystemAssert(initStatus == ErrorStatus::SUCCESS);
		if (initStatus != ErrorStatus::SUCCESS) {
			return ResultStatus::error;
		}

		System::DelayUs(LL_COMP_DELAY_VOLTAGE_SCALER_STAB_US);

		ApplyTriggerMode(parameters.triggerMode);

		return AfterInitialization();
	}


private:
	constexpr uint32 CastOutputPolarity() const {
		switch (parameters.outputPolarity) {
			case OutputPolarity::NotInverted: return LL_COMP_OUTPUTPOL_NONINVERTED;
			case OutputPolarity::Inverted: return LL_COMP_OUTPUTPOL_INVERTED;
		}
		SystemAbort();
		return 0;
	}


	static constexpr uint32 GetExtiLine(COMP_TypeDef* instance) {
	    #if defined(STM32G414xx) || defined(STM32G474xx) || defined(STM32G484xx) || \
	        defined(STM32G473xx) || defined(STM32G483xx)
	    return (instance == COMP1) ? LL_EXTI_LINE_21 :
	           (instance == COMP2) ? LL_EXTI_LINE_22 :
	           (instance == COMP3) ? LL_EXTI_LINE_29 :
	           (instance == COMP4) ? LL_EXTI_LINE_30 :
	           (instance == COMP5) ? LL_EXTI_LINE_31 :
	           (instance == COMP6) ? LL_EXTI_LINE_32 :
	           (instance == COMP7) ? LL_EXTI_LINE_33 : 0;

	    #elif defined(STM32GBK1CB) || defined(STM32G431xx) || defined(STM32G441xx) || \
	          defined(STM32G471xx) || defined(STM32G491xx) || defined(STM32G4A1xx)
	    return (instance == COMP1) ? LL_EXTI_LINE_21 :
	           (instance == COMP2) ? LL_EXTI_LINE_22 :
	           (instance == COMP3) ? LL_EXTI_LINE_29 :
	           (instance == COMP4) ? LL_EXTI_LINE_30 : 0;

	    #elif defined(STM32G411xB) || defined(STM32G411xC)
	    return (instance == COMP1) ? LL_EXTI_LINE_21 :
	           (instance == COMP2) ? LL_EXTI_LINE_22 :
	           (instance == COMP3) ? LL_EXTI_LINE_29 : 0;

	    #else
	    	return 0;
	    #endif
	}
};















