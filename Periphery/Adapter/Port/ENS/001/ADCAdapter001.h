#pragma once
#include <Adapter/ADCAdapter.h>
#include <Utilities/Time/Ticks.h>


using AADC = class ADCAdapter001;


class ADCAdapter001 : public ADCAdapter<CMSDK_ADC_TypeDef> {
public:
	struct ClockDivider {
		static inline constexpr uint8 Div2  = 0;
		static inline constexpr uint8 Div4  = 1;
		static inline constexpr uint8 Div6  = 2;
		static inline constexpr uint8 Div8  = 3;
		static inline constexpr uint8 Div10 = 4;
		static inline constexpr uint8 Div12 = 5;
		static inline constexpr uint8 Div16 = 6;
		static inline constexpr uint8 Div32 = 7;
	};

protected:
	uint8 selectedChannel = 0;
	uint8 samplingTimeReg = 0;	// 0=2clk, 1=3clk, 2=4clk, 3=5clk
	uint8 clockDivider = 0;		// See ClockDivider struct for values


public:
	ADCAdapter001() { }
	ADCAdapter001(CMSDK_ADC_TypeDef *adc, uint8 clkDiv = 0):ADCAdapter(adc), clockDivider(clkDiv) { }


	virtual ~ADCAdapter001() {
		if(peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}



	// Stops the converter: the conversion and the enable bits, and the interrupt enables that ReadByteArrayAsync sets. The
	// device header names no reset bit for this block, so the other registers keep the values Initialization wrote. The clock
	// gate (APB_CLKEN bit 13) stays on: the BSP owns the clock.
	virtual ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		AbortRegular();
		adcHandle->ADC_IER = 0;
		adcHandle->ADC_CTRL &= ~(1 << 0); // ADC_EN = 0
		adcHandle->ADC_INT_CLR = (1 << 0) | (1 << 1);

		dataNeed = 0;
		dataCounter = 0;
		dataPointer = nullptr;
		dataPointerOriginal = nullptr;

		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}



	virtual inline void IrqHandler() override {
		uint32 isr = adcHandle->ADC_ISR;

		// Overrun
		if (isr & (1 << 1)) {
			adcHandle->ADC_INT_CLR = (1 << 1);
			CallError(Error::Overrun);
			return;
		}

		// End of conversion
		if (isr & (1 << 0)) {
			adcHandle->ADC_INT_CLR = (1 << 0);

			lastData = adcHandle->ADC_DATA & 0x0FFF;

			switch (GetResolutionByte()) {
				case 1: *(uint8*)dataPointer = static_cast<uint8>(lastData);   break;
				case 2: *(uint16*)dataPointer = static_cast<uint16>(lastData); break;
				default: break;
			}
			dataPointer += GetResolutionByte();

			if (++dataCounter < dataNeed) {
				// Start next conversion
				adcHandle->ADC_CTRL |= (1 << 8); // ADC_START
				return;
			}

			// All conversions complete
			if (regularParameters.continuousMode == ContinuousMode::Single) {
				adcHandle->ADC_IER &= ~(1 << 0); // Disable EOC interrupt
				adcHandle->ADC_IER &= ~(1 << 1); // Disable OVERRUN interrupt
				dataNeed = 0;
			}

			dataCounter = 0;
			dataPointer = dataPointerOriginal;
			state = ResultStatus::ready;

			CallInterrupt(Irq::Conversion);
		}
	}



	virtual void AbortRegular() override {
		adcHandle->ADC_IER &= ~(1 << 0); // Disable EOC interrupt
		adcHandle->ADC_IER &= ~(1 << 1); // Disable OVERRUN interrupt
		adcHandle->ADC_CTRL &= ~(1 << 8); // Clear ADC_START
		state = ResultStatus::ready;
	}


	virtual void AbortInjected() override {
		state = ResultStatus::ready;
	}


	virtual void AbortWatchDog() override {
		state = ResultStatus::ready;
	}


	virtual void AbortSampling() override {
		state = ResultStatus::ready;
	}


	virtual void AbortConfigurationReady() override {
		state = ResultStatus::ready;
	}



	virtual ResultStatus Calibration() override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		// ENS001 ADC has no calibration
		return ResultStatus::ok;
	}



private:
	inline void OnEnableClock() {
		CMSDK_SYSCON->APB_CLKEN |= (1 << 13); // ADC_PCLK_EN
	}


protected:
	virtual ResultStatus Initialization() override {
		OnEnableClock();

		auto status = BeforeInitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		// Disable ADC before configuration
		adcHandle->ADC_CTRL &= ~(1 << 0); // ADC_EN = 0

		// Set clock divider
		adcHandle->ADC_CLK_DIV = clockDivider & 0x07;

		// Set sampling time
		adcHandle->ADC_SAMP_TIME = samplingTimeReg & 0x03;

		// Configure mode: single conversion, no overrun, no wait
		adcHandle->ADC_CONFG = 0;

		if (regularParameters.continuousMode == ContinuousMode::Continuous) {
			adcHandle->ADC_CONFG |= (1 << 0); // COV_MODE = continuous
		}

		// Disable all interrupts initially
		adcHandle->ADC_IER = 0;

		// Clear any pending interrupt flags
		adcHandle->ADC_INT_CLR = (1 << 0) | (1 << 1);

		return AfterInitialization();
	}



	virtual ResultStatus RegularInitialization(uint8 rankLength) override {
		// ENS001 ADC supports only single channel at a time
		if (rankLength > 1) {
			return ResultStatus::notSupported;
		}

		return ResultStatus::ok;
	}



	virtual ResultStatus InjectedInitialization(uint8 /*rankLength*/) override {
		return ResultStatus::notSupported;
	}



	virtual ResultStatus ReadByteArray(uint8 *buffer, uint16 size) override {
		if (state != ResultStatus::ready) {
			return ResultStatus::busy;
		}

		state = ResultStatus::busy;
		dataNeed = size / GetResolutionByte();
		dataCounter = 0;
		dataPointer = buffer;
		uint32 tickStart = System::GetTick32();

		// Enable ADC
		adcHandle->ADC_CTRL |= (1 << 0); // ADC_EN

		// Set channel
		adcHandle->ADC_CH_SEL = selectedChannel & 0x07;

		// Clear interrupt flags
		adcHandle->ADC_INT_CLR = (1 << 0) | (1 << 1);

		for (dataCounter = 0; dataCounter < dataNeed; dataCounter++) {
			// Start conversion
			adcHandle->ADC_CTRL |= (1 << 8); // ADC_START

			// Poll for EOC
			while (!(adcHandle->ADC_SR & (1 << 0))) { // EOC_FLAG
				if (Ticks::Exceeded(System::GetTick32(), tickStart, timeout)) {
					state = ResultStatus::ready;
					return ResultStatus::timeout;
				}
			}

			// Read data
			lastData = adcHandle->ADC_DATA & 0x0FFF;

			switch (GetResolutionByte()) {
				case 1: *(uint8*)dataPointer = static_cast<uint8>(lastData);   break;
				case 2: *(uint16*)dataPointer = static_cast<uint16>(lastData); break;
				default: break;
			}
			dataPointer += GetResolutionByte();

			// Clear EOC
			adcHandle->ADC_INT_CLR = (1 << 0);
		}

		state = ResultStatus::ready;
		return ResultStatus::ok;
	}



	virtual ResultStatus ReadByteArrayAsync(uint8 *buffer, uint16 size) override {
		if (state != ResultStatus::ready) {
			return ResultStatus::busy;
		}

		state = ResultStatus::busy;
		dataNeed = size / GetResolutionByte();
		dataCounter = 0;
		dataPointer = buffer;
		dataPointerOriginal = buffer;

		// Enable ADC
		adcHandle->ADC_CTRL |= (1 << 0); // ADC_EN

		// Set channel
		adcHandle->ADC_CH_SEL = selectedChannel & 0x07;

		// Clear interrupt flags
		adcHandle->ADC_INT_CLR = (1 << 0) | (1 << 1);

		// Enable EOC and OVERRUN interrupts
		adcHandle->ADC_IER |= (1 << 0); // EOC_INT_EN
		adcHandle->ADC_IER |= (1 << 1); // OVERRUN_INT_EN

		// Start conversion
		adcHandle->ADC_CTRL |= (1 << 8); // ADC_START

		return ResultStatus::ok;
	}



	virtual Result<uint32> SetRegularChannel(const RegularChannel &channel, uint8 rank) override {
		// ENS001 ADC has one regular rank, rank 1; the converter has no other position for a channel
		if (rank != 1) {
			return ResultStatus::notSupported;
		}

		// ENS001 ADC only supports channels 0-7
		if (channel.channel > 7) {
			return ResultStatus::notSupported;
		}

		selectedChannel = channel.channel;

		// Map maxSamplingTimeNs to hardware register: 0=2clk, 1=3clk, 2=4clk, 3=5clk
		if (channel.maxSamplingTimeNs >= 5) {
			samplingTimeReg = 3;
		} else if (channel.maxSamplingTimeNs >= 4) {
			samplingTimeReg = 2;
		} else if (channel.maxSamplingTimeNs >= 3) {
			samplingTimeReg = 1;
		} else {
			samplingTimeReg = 0;
		}
		adcHandle->ADC_SAMP_TIME = samplingTimeReg & 0x03;

		return 0;
	}



	virtual Result<uint32> SetInjectedChannel(const InjecteChannel & /*channel*/, uint8 /*rank*/) override {
		return ResultStatus::notSupported;
	}

};
