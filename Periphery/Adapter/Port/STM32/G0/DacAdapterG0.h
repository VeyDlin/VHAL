#pragma once
#include <Adapter/DacAdapter.h>
#include "DMAAdapterG0.h"


using ADac = class DacAdapterG0;


class DacAdapterG0: public DacAdapter<DAC_TypeDef, ADma> {
public:
	struct TriggerSource {
		static inline constexpr TriggerSourceOption Software       { LL_DAC_TRIG_SOFTWARE };
		static inline constexpr TriggerSourceOption Timer1Trigger  { LL_DAC_TRIG_EXT_TIM1_TRGO };
#if defined(TIM2)
		static inline constexpr TriggerSourceOption Timer2Trigger  { LL_DAC_TRIG_EXT_TIM2_TRGO };
#endif
		static inline constexpr TriggerSourceOption Timer3Trigger  { LL_DAC_TRIG_EXT_TIM3_TRGO };
#if defined(TIM6)
		static inline constexpr TriggerSourceOption Timer6Trigger  { LL_DAC_TRIG_EXT_TIM6_TRGO };
#endif
#if defined(TIM7)
		static inline constexpr TriggerSourceOption Timer7Trigger  { LL_DAC_TRIG_EXT_TIM7_TRGO };
#endif
#if defined(TIM15)
		static inline constexpr TriggerSourceOption Timer15Trigger { LL_DAC_TRIG_EXT_TIM15_TRGO };
#endif
		static inline constexpr TriggerSourceOption InterruptLine9 { LL_DAC_TRIG_EXT_EXTI_LINE9 };
	};




public:
	DacAdapterG0() { }

	DacAdapterG0(DAC_TypeDef *dac, uint8 channel):DacAdapter(dac, channel) {

	}


	~DacAdapterG0() {
		if(peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}




	virtual inline void IrqHandler() override {
		DmaUnderrunInterrupt();
	}




	virtual ResultStatus Write(uint16 val) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		LL_DAC_ConvertData12RightAligned(dacHandle, CastChannel(), val);
		return ResultStatus::ok;
	}





	virtual ResultStatus Enable() override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (LL_DAC_IsEnabled(dacHandle, CastChannel())) {
			return ResultStatus::ok;
		}

		LL_DAC_Enable(dacHandle, CastChannel());
		System::DelayUs(LL_DAC_DELAY_STARTUP_VOLTAGE_SETTLING_US);
		return ResultStatus::ok;
	}





	virtual ResultStatus Disable() override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (LL_DAC_IsEnabled(dacHandle, CastChannel())) {
			LL_DAC_Disable(dacHandle, CastChannel());
		}
		return ResultStatus::ok;
	}


	virtual void EnableDmaRequest() override {
		LL_DAC_EnableDMAReq(dacHandle, CastChannel());
	}


	virtual void DisableDmaRequest() override {
		LL_DAC_DisableDMAReq(dacHandle, CastChannel());
	}


	virtual void EnableTrigger() override {
		LL_DAC_EnableTrigger(dacHandle, CastChannel());
	}


	virtual void DisableTrigger() override {
		LL_DAC_DisableTrigger(dacHandle, CastChannel());
	}


	// count is in samples of 16 bits. The DMA must move 16-bit items, so the count is not doubled.
	virtual ResultStatus WriteContinuous(uint16 *buffer, uint32 count) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (dma == nullptr) {
			return ResultStatus::notAvailable;
		}

		ResultStatus status = CheckDma();
		if (status != ResultStatus::ok) {
			return status;
		}

		status = dma->Start(buffer, reinterpret_cast<uint16*>(static_cast<uintptr_t>(GetDataRegisterAddress())), count);
		if (status != ResultStatus::ok) {
			return status;
		}
		ClearFlag_DmaUnderrun();
		EnableDmaRequest();
		EnableTrigger();
		EnableIT_DmaUnderrun();
		return ResultStatus::ok;
	}


	virtual ResultStatus StopDma() override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (dma == nullptr) {
			return ResultStatus::notAvailable;
		}
		DisableIT_DmaUnderrun();
		DisableDmaRequest();
		DisableTrigger();
		return dma->Stop();
	}


	// Turns the channel off. The underrun interrupt, the DMA request and the trigger of this channel are disabled, then the
	// channel itself. LL_DAC_DeInit is not called: it resets both DAC channels, and the other channel belongs to another adapter.
	// The DMA channel that feeds this output belongs to its DMA adapter, which stops it. The configuration is kept.
	virtual ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		DisableIT_DmaUnderrun();
		DisableDmaRequest();
		DisableTrigger();

		if (LL_DAC_IsEnabled(dacHandle, CastChannel())) {
			LL_DAC_Disable(dacHandle, CastChannel());
		}

		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}


protected:
	inline void DmaUnderrunInterrupt() {
		bool active, enabled;

		if (dacChannel == 1) {
			active = LL_DAC_IsActiveFlag_DMAUDR1(dacHandle);
			enabled = LL_DAC_IsEnabledIT_DMAUDR1(dacHandle);
		} else {
			active = LL_DAC_IsActiveFlag_DMAUDR2(dacHandle);
			enabled = LL_DAC_IsEnabledIT_DMAUDR2(dacHandle);
		}

		if (!active || !enabled) {
			return;
		}

		CallError(Error::DmaUnderrun);

		if (dacChannel == 1) {
			LL_DAC_ClearFlag_DMAUDR1(dacHandle);
		} else {
			LL_DAC_ClearFlag_DMAUDR2(dacHandle);
		}
	}


	inline void EnableIT_DmaUnderrun() {
		if (dacChannel == 1) {
			LL_DAC_EnableIT_DMAUDR1(dacHandle);
		} else {
			LL_DAC_EnableIT_DMAUDR2(dacHandle);
		}
	}


	inline void DisableIT_DmaUnderrun() {
		if (dacChannel == 1) {
			LL_DAC_DisableIT_DMAUDR1(dacHandle);
		} else {
			LL_DAC_DisableIT_DMAUDR2(dacHandle);
		}
	}


	inline void ClearFlag_DmaUnderrun() {
		if (dacChannel == 1) {
			LL_DAC_ClearFlag_DMAUDR1(dacHandle);
		} else {
			LL_DAC_ClearFlag_DMAUDR2(dacHandle);
		}
	}


	virtual ResultStatus Initialization() override {
		auto status = BeforeInitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		LL_DAC_InitTypeDef init = {
			.TriggerSource = parameters.triggerSource.Get() != 0
			? parameters.triggerSource.Get()
			: LL_DAC_TRIG_SOFTWARE,
			.WaveAutoGeneration = LL_DAC_WAVE_AUTO_GENERATION_NONE,
			.WaveAutoGenerationConfig = LL_DAC_NOISE_LFSR_UNMASK_BIT0,
			.OutputBuffer = CastOutputBuffer(),
			.OutputConnection = LL_DAC_OUTPUT_CONNECT_GPIO,
			.OutputMode = LL_DAC_OUTPUT_MODE_NORMAL
		};

		SystemAssert(LL_DAC_Init(dacHandle, CastChannel(), &init) == ErrorStatus::SUCCESS);

		return AfterInitialization();
	}


	virtual uint32 GetDataRegisterAddress() override {
		return LL_DAC_DMA_GetRegAddr(dacHandle, CastChannel(),
			LL_DAC_DMA_REG_DATA_12BITS_RIGHT_ALIGNED);
	}


private:
	// The DMA must carry the request of this channel, move 16-bit items in the memory-to-peripheral direction.
	ResultStatus CheckDma() const {
		// A continuous output repeats the buffer, so the DMA must be circular. A normal transfer stops after one pass.
		if (!dma->GetParameters().circularMode) {
			return ResultStatus::invalidParameter;
		}

		return dma->CheckPeripheral(
			DmaRequestLine(),
			ADma::Direction::MemoryToPeripheral,
			ADma::DataWidth::B16
		);
	}


	uint32 DmaRequestLine() const {
		return dacChannel == 1
			? ADma::Peripheral::Dac1Channel1.Get()
			: ADma::Peripheral::Dac1Channel2.Get();
	}


	constexpr uint32 CastChannel() const {
		switch (dacChannel) {
			case 1: return LL_DAC_CHANNEL_1;
			case 2: return LL_DAC_CHANNEL_2;
		}
		SystemAbort();
		return 0;
	}


	constexpr uint32 CastOutputBuffer() const {
		switch (parameters.outputBuffer) {
			case OutputBuffer::Enable: return LL_DAC_OUTPUT_BUFFER_ENABLE;
			case OutputBuffer::Disable: return LL_DAC_OUTPUT_BUFFER_DISABLE;
		}
		SystemAbort();
		return 0;
	}
};