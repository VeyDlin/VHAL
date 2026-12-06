#pragma once
#include <Adapter/DACAdapter.h>
#include "DMAAdapterF1.h"


using ADAC = class DACAdapterF1;


// DAC on the STM32F1 high-density and connectivity-line parts (RM0008 section 12), one channel per adapter. The part has the DAC
// macro only where the DAC exists, and the adapter is compiled only then. The BSP enables the DAC clock (RCC_APB1ENR DACEN) and
// configures the pin in analog mode. The F1 DAC has no interrupt, so the BSP does not forward a vector to IrqHandler().
//
// Trigger: a triggerSource that is not set starts on software. A named TriggerSource is written as its TSEL1 code (RM0008
// Table 74), and Timer 6 is that code zero, so it is not the same as no choice. TSEL 001 is TIM8 TRGO on the high-density
// parts and TIM3 TRGO on the connectivity line; the name is chosen by the part.
//
// Not on the F1, and so not in the contract's options: the noise and triangle wave generation (WAVE1 is written as off on every
// configuration), the dual-channel mode (the adapter writes only the single-channel registers), and the sample-and-hold and
// internal-connection outputs of the contract, which are refused with invalidParameter. The F1 has no status register, so
// Error::DmaUnderrun is never reported.
//
// Continuous output: WriteContinuous() starts the DMA attached with SetDMA(), and StopDMA() stops it. The channel needs a
// hardware trigger, a timer or an external line. The default trigger is software, and a software trigger is refused with
// invalidParameter. The DMA must be DMA2 channel 3 for channel 1 or DMA2 channel 4 for channel 2, with the DAC request of that
// channel (RM0008 Table 79), in memory-to-peripheral direction with 16-bit items, circular, and its memory side must increment
// while the peripheral side stays fixed (AddressMode::IncrementingToFixed). Any other DMA is refused with invalidParameter, and
// the channel is not started. StopDMA() stops the attached DMA without checking it against these rules. The adapter does not
// configure the DMA; the application does that with the DMA adapter's SetParameters().


class DACAdapterF1: public DACAdapter<DAC_TypeDef, ADMA> {
private:
	constexpr static uint32 explicitSourceFlag = 0x80000000U;
	constexpr static uint32 dmaRequestChannel1 = 3;
	constexpr static uint32 dmaRequestChannel2 = 4;



public:
	// The named sources are their TSEL1 codes. The code of Timer 6 is zero, which an option left unset also has, so the
	// explicit flag tells the two apart: an unset option starts on software.
	struct TriggerSource {
		static inline constexpr TriggerSourceOption Software        { LL_DAC_TRIG_SOFTWARE | explicitSourceFlag };
		static inline constexpr TriggerSourceOption Timer2Trigger   { LL_DAC_TRIG_EXT_TIM2_TRGO | explicitSourceFlag };
		static inline constexpr TriggerSourceOption Timer4Trigger   { LL_DAC_TRIG_EXT_TIM4_TRGO | explicitSourceFlag };
		static inline constexpr TriggerSourceOption Timer5Trigger   { LL_DAC_TRIG_EXT_TIM5_TRGO | explicitSourceFlag };
		static inline constexpr TriggerSourceOption Timer6Trigger   { LL_DAC_TRIG_EXT_TIM6_TRGO | explicitSourceFlag };
		static inline constexpr TriggerSourceOption Timer7Trigger   { LL_DAC_TRIG_EXT_TIM7_TRGO | explicitSourceFlag };
#ifdef TIM8
		static inline constexpr TriggerSourceOption Timer8Trigger   { LL_DAC_TRIG_EXT_TIM8_TRGO | explicitSourceFlag };
#else
		static inline constexpr TriggerSourceOption Timer3Trigger   { LL_DAC_TRIG_EXT_TIM3_TRGO | explicitSourceFlag };
#endif
		static inline constexpr TriggerSourceOption InterruptLine9  { LL_DAC_TRIG_EXT_EXTI_LINE9 | explicitSourceFlag };
	};



public:
	DACAdapterF1() { }

	DACAdapterF1(DAC_TypeDef *dac, uint8 channel):DACAdapter(dac, channel) {

	}



	// The channel is enabled only when the configuration was accepted. The base class enables it either way.
	virtual void SetParameters(Parameters val) override {
		parameters = val;

		if (Initialization() == ResultStatus::ok) {
			peripheryState = PeripheryState::initialized;
			Enable();
		}
	}


	virtual ~DACAdapterF1() {
		if(peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}


	// Turns this channel off: its trigger, its DMA request and the channel. The channel's other registers keep the values that
	// Initialization() wrote. The DMA is not stopped here, because the DMA adapter owns it and stops it in its own
	// Deinitialization(). LL_DAC_DeInit is not called: it resets the whole DAC through the DAC clock's reset bit, so the other
	// channel would stop too.
	virtual ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		DisableDMARequest();
		DisableTrigger();
		Disable();

		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}



	// The F1 DAC has no interrupt, so there is nothing to serve. The underrun is not reported on this part.
	virtual inline void IrqHandler() override {
	}




	virtual ResultStatus Write(uint16 val) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		LL_DAC_ConvertData12RightAligned(dacHandle, CastChannel(), val);
		return ResultStatus::ok;
	}





	virtual ResultStatus Enable() override {
		if (peripheryState == PeripheryState::deinitialized) {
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
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (LL_DAC_IsEnabled(dacHandle, CastChannel())) {
			LL_DAC_Disable(dacHandle, CastChannel());
		}
		return ResultStatus::ok;
	}





	virtual void EnableDMARequest() override {
		LL_DAC_EnableDMAReq(dacHandle, CastChannel());
	}





	virtual void DisableDMARequest() override {
		LL_DAC_DisableDMAReq(dacHandle, CastChannel());
	}





	virtual void EnableTrigger() override {
		LL_DAC_EnableTrigger(dacHandle, CastChannel());
	}





	virtual void DisableTrigger() override {
		LL_DAC_DisableTrigger(dacHandle, CastChannel());
	}





	// count is in samples of 16 bits. The DMA moves 16-bit items, so the count is not doubled.
	virtual ResultStatus WriteContinuous(uint16 *buffer, uint32 count) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (dma == nullptr) {
			return ResultStatus::notAvailable;
		}

		// A software trigger writes one DMA request per SWTRIG write, so it cannot clock a continuous output.
		if (IsSoftwareTrigger()) {
			return ResultStatus::invalidParameter;
		}

		ResultStatus status = CheckDma();
		if (status != ResultStatus::ok) {
			return status;
		}

		status = dma->Start(buffer, reinterpret_cast<uint16*>(static_cast<uintptr_t>(GetDataRegisterAddress())), count);
		if (status != ResultStatus::ok) {
			return status;
		}

		EnableDMARequest();
		EnableTrigger();
		return ResultStatus::ok;
	}





	virtual ResultStatus StopDMA() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (dma == nullptr) {
			return ResultStatus::notAvailable;
		}

		DisableDMARequest();
		DisableTrigger();
		return dma->Stop();
	}





	virtual uint32 GetDataRegisterAddress() override {
		return LL_DAC_DMA_GetRegAddr(dacHandle, CastChannel(), LL_DAC_DMA_REG_DATA_12BITS_RIGHT_ALIGNED);
	}





protected:
	// The F1 contract has no wave generation, so the wave is written as off. The noise and triangle modes are not reached here.
	virtual ResultStatus Initialization() override {
		if (parameters.outputMode == OutputMode::SampleHold || parameters.outputConnection == OutputConnection::Internal) {
			return ResultStatus::invalidParameter;
		}

		ResultStatus status = BeforeInitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		LL_DAC_InitTypeDef init = {
			.TriggerSource = CastTriggerSource(),
			.WaveAutoGeneration = LL_DAC_WAVE_AUTO_GENERATION_NONE,
			.WaveAutoGenerationConfig = LL_DAC_NOISE_LFSR_UNMASK_BIT0,
			.OutputBuffer = CastOutputBuffer()
		};

		SystemAssert(LL_DAC_Init(dacHandle, CastChannel(), &init) == ErrorStatus::SUCCESS);

		LL_DAC_Enable(dacHandle, CastChannel());
		System::DelayUs(LL_DAC_DELAY_STARTUP_VOLTAGE_SETTLING_US);

		return AfterInitialization();
	}




private:
	// The DMA must be the channel this DAC channel is wired to, with the DAC request of that channel, memory to peripheral, 16-bit
	// items, circular, and the holding register fixed on the peripheral side (RM0008 Table 79 and section 12.3.7).
	ResultStatus CheckDma() const {
		uint32 channel = (dacChannel == 1) ? dmaRequestChannel1 : dmaRequestChannel2;
		if (!dma->IsChannel(DMA2, channel)) {
			return ResultStatus::invalidParameter;
		}

		// The holding register is fixed, so the peripheral side must not increment. The memory side must.
		if (dma->GetParameters().addressMode != ADMA::AddressMode::IncrementingToFixed) {
			return ResultStatus::invalidParameter;
		}

		// A continuous output repeats the buffer, so the DMA must be circular. A normal transfer stops after one pass.
		if (!dma->GetParameters().circularMode) {
			return ResultStatus::invalidParameter;
		}

		uint32 request = (dacChannel == 1) ? ADMA::Peripheral::DacChannel1.Get() : ADMA::Peripheral::DacChannel2.Get();
		return dma->CheckPeripheral(request, ADMA::Direction::MemoryToPeripheral, ADMA::DataWidth::B16);
	}


	// An unset option and the Software option both resolve to the software TSEL1 code.
	bool IsSoftwareTrigger() const {
		return CastTriggerSource() == LL_DAC_TRIG_SOFTWARE;
	}


	constexpr uint32 CastChannel() const {
		switch (dacChannel) {
			case 1: return LL_DAC_CHANNEL_1;
			case 2: return LL_DAC_CHANNEL_2;
		}
		SystemAbort();
		return 0;
	}


	// An option with no explicit source starts on software. A named source is written as its TSEL1 code.
	constexpr uint32 CastTriggerSource() const {
		uint32 source = parameters.triggerSource.Get();

		if ((source & explicitSourceFlag) == 0) {
			return LL_DAC_TRIG_SOFTWARE;
		}

		return source & ~explicitSourceFlag;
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
