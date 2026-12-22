#pragma once
#include <Adapter/DacPairAdapter.h>
#include "DmaAdapterG4.h"


using ADacPair = class DacPairAdapterG4;


// The two channels of one DAC instance of the STM32G4, written as one unit. The pair owns the DAC instance: a DacAdapterG4 on the same
// instance writes the trigger of its own channel and checks only its own underrun flag, so the two must not run together.
// Write() stores both values with one write of DHR12RD, and WriteContinuous() DMAs 32-bit words into that register. The DMA request is
// the one of channel 1 only, as HAL_DACEx_DualStart_DMA does (Drivers/HAL/Src/stm32g4xx_hal_dac_ex.c, lines 232 to 320, the address of
// DHR12RD at line 290; https://github.com/STMicroelectronics/stm32g4xx-hal-driver/blob/master/Src/stm32g4xx_hal_dac_ex.c). Only DMAUDR1
// is checked, because only DMAEN1 is set. Whether DMAEN1 alone clocks both channels is not verified against RM0440, which is not in this
// worktree.
// The output enables of both channels are written in one write of CR, and so are the triggers and the DMA request. The two triggers
// are set together so that both channels are armed at the same moment.
// LL_DAC_Init() refuses a channel that is enabled: it writes nothing and returns an error (Drivers/HAL/Src/stm32g4xx_ll_dac.c line 313 and
// lines 386 to 387). SetParameters() therefore returns busy while either output is enabled, before any write: the caller calls Disable()
// first.
// DAC2 has one channel on the devices whose HAL IS_DAC_CHANNEL allows only channel 1 (Drivers/HAL/Inc/stm32g4xx_hal_dac.h lines 506 to 511:
// STM32G414, G473, G474 and G484). On those devices the pair refuses DAC2 with notSupported.
// The DMA must be circular, memory to peripheral, with words on both sides and the request of channel 1. A count is in words, at most 65535
// per start, because the DMA counts its own items.
class DacPairAdapterG4: public DacPairAdapter<DAC_TypeDef, ADma> {
public:
	struct TriggerSource {
		static inline constexpr TriggerSourceOption Software        { LL_DAC_TRIG_SOFTWARE };
		static inline constexpr TriggerSourceOption Timer1Trigger   { LL_DAC_TRIG_EXT_TIM1_TRGO };
		static inline constexpr TriggerSourceOption Timer8Trigger   { LL_DAC_TRIG_EXT_TIM8_TRGO };
		static inline constexpr TriggerSourceOption Timer7Trigger   { LL_DAC_TRIG_EXT_TIM7_TRGO };
		static inline constexpr TriggerSourceOption Timer15Trigger  { LL_DAC_TRIG_EXT_TIM15_TRGO };
		static inline constexpr TriggerSourceOption Timer2Trigger   { LL_DAC_TRIG_EXT_TIM2_TRGO };
		static inline constexpr TriggerSourceOption Timer4Trigger   { LL_DAC_TRIG_EXT_TIM4_TRGO };
		static inline constexpr TriggerSourceOption Timer6Trigger   { LL_DAC_TRIG_EXT_TIM6_TRGO };
		static inline constexpr TriggerSourceOption Timer3Trigger   { LL_DAC_TRIG_EXT_TIM3_TRGO };
		static inline constexpr TriggerSourceOption InterruptLine9  { LL_DAC_TRIG_EXT_EXTI_LINE9 };
	};


private:
	static constexpr uint32 outputEnableBits = DAC_CR_EN1 | DAC_CR_EN2;
	static constexpr uint32 triggerBits = DAC_CR_TEN1 | DAC_CR_TEN2;
	static constexpr uint32 dmaRequestBits = DAC_CR_DMAEN1;
	static constexpr uint32 underrunInterruptBits = DAC_CR_DMAUDRIE1;

	// Every control bit that the pair writes, on both channels, so Deinitialization() can clear them in one write.
	static constexpr uint32 controlBits = DAC_CR_EN1 | DAC_CR_EN2 | DAC_CR_TEN1 | DAC_CR_TEN2 | DAC_CR_DMAEN1 | DAC_CR_DMAEN2
		| DAC_CR_DMAUDRIE1 | DAC_CR_DMAUDRIE2;


public:
	explicit DacPairAdapterG4(DAC_TypeDef *dac): DacPairAdapter(dac) { }


	~DacPairAdapterG4() {
		if (peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}


	virtual inline void IrqHandler() override {
		if (!LL_DAC_IsActiveFlag_DMAUDR1(dacHandle) || !LL_DAC_IsEnabledIT_DMAUDR1(dacHandle)) {
			return;
		}

		CallError(Error::DmaUnderrun);
		LL_DAC_ClearFlag_DMAUDR1(dacHandle);
	}


	virtual ResultStatus Write(uint16 first, uint16 second) override {
		if (peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		dacHandle->DHR12RD = Pack(first, second);
		return ResultStatus::ok;
	}


	// Both output enables change in one write of CR. The startup delay runs once, after that write.
	virtual ResultStatus Enable() override {
		if (peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		if ((dacHandle->CR & outputEnableBits) == outputEnableBits) {
			return ResultStatus::ok;
		}

		dacHandle->CR |= outputEnableBits;
		System::DelayUs(LL_DAC_DELAY_STARTUP_VOLTAGE_SETTLING_US);
		return ResultStatus::ok;
	}


	virtual ResultStatus Disable() override {
		if (peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		dacHandle->CR &= ~outputEnableBits;
		return ResultStatus::ok;
	}


	// The trigger of both channels and the DMA request of channel 1 are set in one write of CR, then the underrun interrupt is enabled.
	// The DMA starts before the request is set, so no request reaches the DAC before the DMA runs. The underrun flag is cleared before the
	// request is set, so an underrun from an earlier run is not reported.
	virtual ResultStatus WriteContinuous(uint32 *words, uint32 count) override {
		if (peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		if (dma == nullptr) {
			return ResultStatus::notAvailable;
		}

		ResultStatus status = CheckDma();
		if (status != ResultStatus::ok) {
			return status;
		}

		status = dma->Start(words, reinterpret_cast<uint32 *>(static_cast<std::uintptr_t>(GetDataRegisterAddress())), count);
		if (status != ResultStatus::ok) {
			return status;
		}

		ClearDmaUnderrunFlag();
		dacHandle->CR |= triggerBits | dmaRequestBits;
		EnableDmaUnderrunInterrupt();
		return ResultStatus::ok;
	}


	// Clears the trigger of both channels, the DMA request of channel 1 and its underrun interrupt in one write of CR, then stops the DMA.
	// The outputs stay enabled. The interrupt is cleared with the request, so an underrun after this call is not reported.
	virtual ResultStatus StopDma() override {
		if (peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		if (dma == nullptr) {
			return ResultStatus::notAvailable;
		}

		dacHandle->CR &= ~(triggerBits | dmaRequestBits | underrunInterruptBits);
		return dma->Stop();
	}


	// The address of DHR12RD, taken from the register as HAL_DACEx_DualStart_DMA takes it (stm32g4xx_hal_dac_ex.c line 290). The per-channel
	// address of LL_DAC_DMA_GetRegAddr() does not name this register.
	virtual uint32 GetDataRegisterAddress() override {
		return static_cast<uint32>(reinterpret_cast<std::uintptr_t>(&dacHandle->DHR12RD));
	}


	// Turns both channels off: their output enables, triggers, DMA requests and DMA underrun interrupts, in one write of CR. LL_DAC_DeInit()
	// is not called, because it resets both channels. The DMA is not stopped here: the DMA adapter owns it and stops it in its own
	// Deinitialization(). The configuration that Initialization() wrote stays, and so do the parameters.
	virtual ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		dacHandle->CR &= ~controlBits;
		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}


protected:
	virtual ResultStatus Initialization() override {
		if (!HasSecondChannel()) {
			return ResultStatus::notSupported;
		}

		if (IsAnyOutputEnabled()) {
			return ResultStatus::busy;
		}

		ResultStatus status = BeforeInitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		InitializeChannel(LL_DAC_CHANNEL_1, parameters.first);
		InitializeChannel(LL_DAC_CHANNEL_2, parameters.second);
		return AfterInitialization();
	}


private:
	// The same devices as the HAL's IS_DAC_CHANNEL (Drivers/HAL/Inc/stm32g4xx_hal_dac.h lines 506 to 511): on them DAC2 has one channel. A pair
	// needs both channels, so the DAC2 instance is refused there. On the other devices DAC2 has both channels, and it is accepted.
	bool HasSecondChannel() const {
#if defined(DAC2) && (defined(STM32G414xx) || defined(STM32G473xx) || defined(STM32G474xx) || defined(STM32G484xx))
		if (dacHandle == DAC2) {
			return false;
		}
#endif
		return true;
	}


	bool IsAnyOutputEnabled() const {
		return (dacHandle->CR & outputEnableBits) != 0;
	}


	// The DMA must carry the request of channel 1, move words in the memory-to-peripheral direction, and be circular, because a continuous
	// output repeats the buffer. A normal transfer stops after one pass, so it is refused.
	ResultStatus CheckDma() const {
		if (!dma->GetParameters().circularMode) {
			return ResultStatus::invalidParameter;
		}

		return dma->CheckPeripheral(
			DmaRequestLine(),
			ADma::Direction::MemoryToPeripheral,
			ADma::DataWidth::B32
		);
	}


	// The request of channel 1 of this DAC instance. A request that no DMAMUX entry carries is 0xFFFFFFFFU, so the check refuses it.
	uint32 DmaRequestLine() const {
		if (dacHandle == DAC1) {
			return ADma::Peripheral::Dac1Channel1.Get();
		}

#if defined(DAC3)
		if (dacHandle == DAC3) {
			return ADma::Peripheral::Dac3Channel1.Get();
		}
#endif

#if defined(DAC4)
		if (dacHandle == DAC4) {
			return ADma::Peripheral::Dac4Channel1.Get();
		}
#endif

		return 0xFFFFFFFFU;
	}


	// Writes the output settings of one channel. The trigger is the same for both channels, and software when triggerSource is 0.
	void InitializeChannel(uint32 channel, const Channel &settings) {
		LL_DAC_InitTypeDef init = {
			.TriggerSource = parameters.triggerSource.Get() != 0
				? parameters.triggerSource.Get()
				: LL_DAC_TRIG_SOFTWARE,
			.TriggerSource2 = LL_DAC_TRIG_SOFTWARE,
			.WaveAutoGeneration = LL_DAC_WAVE_AUTO_GENERATION_NONE,
			.WaveAutoGenerationConfig = LL_DAC_NOISE_LFSR_UNMASK_BIT0,
			.OutputBuffer = CastOutputBuffer(settings.outputBuffer),
			.OutputConnection = CastOutputConnection(settings.outputConnection),
			.OutputMode = CastOutputMode(settings.outputMode)
		};

		LL_DAC_SetSignedFormat(dacHandle, channel, LL_DAC_SIGNED_FORMAT_DISABLE);
		SystemAssert(LL_DAC_Init(dacHandle, channel, &init) == ErrorStatus::SUCCESS);
		LL_DAC_DisableDMADoubleDataMode(dacHandle, channel);
	}


	void EnableDmaUnderrunInterrupt() {
		dacHandle->CR |= underrunInterruptBits;
	}


	void ClearDmaUnderrunFlag() {
		LL_DAC_ClearFlag_DMAUDR1(dacHandle);
	}


	static constexpr uint32 CastOutputBuffer(OutputBuffer value) {
		switch (value) {
			case OutputBuffer::Enable:
				return LL_DAC_OUTPUT_BUFFER_ENABLE;
			case OutputBuffer::Disable:
				return LL_DAC_OUTPUT_BUFFER_DISABLE;
		}
		SystemAbort();
		return 0;
	}


	static constexpr uint32 CastOutputConnection(OutputConnection value) {
		switch (value) {
			case OutputConnection::External:
				return LL_DAC_OUTPUT_CONNECT_GPIO;
			case OutputConnection::Internal:
				return LL_DAC_OUTPUT_CONNECT_INTERNAL;
		}
		SystemAbort();
		return 0;
	}


	static constexpr uint32 CastOutputMode(OutputMode value) {
		switch (value) {
			case OutputMode::Normal:
				return LL_DAC_OUTPUT_MODE_NORMAL;
			case OutputMode::SampleHold:
				return LL_DAC_OUTPUT_MODE_SAMPLE_AND_HOLD;
		}
		SystemAbort();
		return 0;
	}
};
