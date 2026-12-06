#pragma once
#include <Adapter/UARTAdapter.h>
#include <Utilities/Time/Ticks.h>
#include <Adapter/Port/STM32/Common/UARTWordLength.h>


using AUART = class UARTAdapterF1;


// The USART of the STM32F1 (USART v1 without the 8x oversampling bit, RM0008 section 27). The USART1 is on APB2 and USART2 and
// USART3 on APB1, with the pin remap of AFIO (section 9.3). Only 16x oversampling exists here: an 8x setting is refused with
// notSupported before any register is written.
class UARTAdapterF1: public UARTAdapter<USART_TypeDef> {
public:
	UARTAdapterF1() { }

	UARTAdapterF1(USART_TypeDef *uart):UARTAdapter(uart) {

	}


	~UARTAdapterF1() {
		if(peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}





	virtual void AbortReceive() override {
		LL_USART_DisableIT_RXNE(uartHandle); 	// receive data interrupt
		LL_USART_DisableIT_PE(uartHandle); 		// parity error interrupt
		LL_USART_DisableIT_ERROR(uartHandle); 	// error interrupt (Frame error, noise error, overrun error)

		continuousAsyncRxMode = false;
		rxDataCounter = 0;
		rxDataNeed = 0;
		rxDataPointer = nullptr;
		rxState = ResultStatus::ready;
	}





	virtual void AbortTransmit() override {
		LL_USART_DisableIT_TXE(uartHandle);		// transmit register empty interrupt
		LL_USART_DisableIT_TC(uartHandle);		// transmission complete interrupt

		txDataCounter = 0;
		txDataNeed = 0;
		txDataPointer = nullptr;
		txState = ResultStatus::ready;
	}





	virtual void IrqHandler() override {
		ErrorInterrupt();
		ReceiveInterrupt();
		TransmitInterrupt();
		EndTransmitInterrupt();
	}



	// Ends the transfers and the interrupts of this USART, then resets its own instance through its own RCC reset bit. The
	// clock, the pins and the NVIC line are left to the BSP's afterPeripheryDeinitialization. A failed reset returns error and
	// leaves the state and the after-hook alone.
	virtual ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		AbortTransmit();
		AbortReceive();
		continuousAsyncTxMode = false;
		lastRxData = 0;

		if(LL_USART_DeInit(uartHandle) != ErrorStatus::SUCCESS) {
			return ResultStatus::error;
		}

		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}







protected:
	virtual ResultStatus Initialization() override {
		if(parameters.overSampling != OverSampling::B16) {
			return ResultStatus::notSupported;
		}

		// The USART has an 8-bit and a 9-bit word only. Seven data bits without parity has no word, so it is refused
		// before the clock or any register is touched.
		UARTWordChoice word = ChooseUARTWordLength(parameters.dataBits == DataBits::B7, parameters.parity != Parity::None, false);
		if(!word.supported) {
			return ResultStatus::notSupported;
		}

		auto status = BeforeInitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		LL_USART_InitTypeDef init = {
			.BaudRate = parameters.baudRate,
			.DataWidth = CastWordLength(word.wordLength),
			.StopBits = CastStopBits(),
			.Parity = CastParity(),
			.TransferDirection = CastMode(),
			.HardwareFlowControl = CastFlowControl(),
			.OverSampling = LL_USART_OVERSAMPLING_16
		};

		// LL_USART_Init leaves an enabled USART as it is, so a running port is disabled first.
		LL_USART_Disable(uartHandle);
		SystemAssert(LL_USART_Init(uartHandle, &init) == ErrorStatus::SUCCESS);

		LL_USART_ConfigAsyncMode(uartHandle);
		LL_USART_Enable(uartHandle);

		return AfterInitialization();
	}





	virtual inline ResultStatus WriteByteArray(uint8* buffer, uint32 size) override {
		if (txState != ResultStatus::ready) {
			return ResultStatus::busy;
		}

		txState = ResultStatus::busy;
		txDataNeed = size;
		txDataPointer = buffer;
		uint32 tickStart = System::GetTick32();

		for (txDataCounter = 0; txDataCounter < txDataNeed; txDataCounter++) {
			while(!LL_USART_IsActiveFlag_TXE(uartHandle)) {
				if (Ticks::Exceeded(System::GetTick32(), tickStart, timeout)) {
					txState = ResultStatus::ready;
					return ResultStatus::timeout;
				}
			}

			LL_USART_TransmitData8(uartHandle, *(uint8*)txDataPointer++);
		}

		while(!LL_USART_IsActiveFlag_TC(uartHandle)) {
			if (Ticks::Exceeded(System::GetTick32(), tickStart, timeout)) {
				txState = ResultStatus::ready;
				return ResultStatus::timeout;
			}
		}

		txState = ResultStatus::ready;
		return ResultStatus::ok;
	}





	virtual inline ResultStatus ReadByteArray(uint8 *buffer, uint32 size) override {
		if (rxState != ResultStatus::ready) {
			return ResultStatus::busy;
		}

		rxState = ResultStatus::busy;
		rxDataNeed = size;
		rxDataPointer = buffer;
		uint32 tickStart = System::GetTick32();

		for (rxDataCounter = 0; rxDataCounter < rxDataNeed; rxDataCounter++) {
			while(!LL_USART_IsActiveFlag_RXNE(uartHandle)) {
				if (Ticks::Exceeded(System::GetTick32(), tickStart, timeout)) {
					rxState = ResultStatus::ready;
					return ResultStatus::timeout;
				}
			}

			uint8 mask = UARTReceiveMask(parameters.dataBits == DataBits::B7);
			lastRxData = LL_USART_ReceiveData8(uartHandle) & mask;
			*rxDataPointer++ = lastRxData;
		}

		rxState = ResultStatus::ready;
		return ResultStatus::ok;
	}





	virtual inline ResultStatus WriteByteArrayAsync(uint8* buffer, uint32 size) override {
		if (txState != ResultStatus::ready) {
			return ResultStatus::busy;
		}

		txState = ResultStatus::busy;
		txDataPointer = buffer;
		txDataNeed = size;
		txDataCounter = 0;

		LL_USART_EnableIT_TXE(uartHandle);	// transmit register empty interrupt

		return ResultStatus::ok;
	}





	virtual inline ResultStatus ReadByteArrayAsync(uint8* buffer, uint32 size) override {
		if (rxState != ResultStatus::ready) {
			return ResultStatus::busy;
		}

		rxState = ResultStatus::busy;
		rxDataPointer = buffer;
		rxDataNeed = size;
		rxDataCounter = 0;

		// A waiting byte is kept: the receive interrupt enabled below reads it, and that read clears the flags. The clear
		// here reads the data register, so it runs only when no byte is waiting.
		if(!LL_USART_IsActiveFlag_RXNE(uartHandle) && AnyErrorFlag()) {
			LL_USART_ClearFlag_ORE(uartHandle);
		}

		LL_USART_EnableIT_PE(uartHandle);		// parity error interrupt
		LL_USART_EnableIT_RXNE(uartHandle);		// receive data interrupt
		LL_USART_EnableIT_ERROR(uartHandle);	// error interrupt (Frame error, noise error, overrun error)

		return ResultStatus::ok;
	}





	virtual ResultStatus StartContinuousAsyncTxMode() override {
		return ResultStatus::notSupported;
	}





	virtual ResultStatus StopContinuousAsyncTxMode() override {
		return ResultStatus::notSupported;
	}





	// The base class sets continuousAsyncRxMode before this call, so the receive interrupt sees it as soon as it is enabled.
	virtual ResultStatus StartContinuousAsyncRxMode() override {
		if (rxState != ResultStatus::ready) {
			return ResultStatus::busy;
		}

		rxState = ResultStatus::busy;

		LL_USART_EnableIT_PE(uartHandle);		// parity error interrupt
		LL_USART_EnableIT_RXNE(uartHandle);		// receive data interrupt
		LL_USART_EnableIT_ERROR(uartHandle);	// error interrupt (Frame error, noise error, overrun error)

		return ResultStatus::ok;
	}





	virtual ResultStatus StopContinuousAsyncRxMode() override {
		if(!continuousAsyncRxMode) {
			return ResultStatus::notAvailable;
		}

		LL_USART_DisableIT_PE(uartHandle); 		// parity error interrupt
		LL_USART_DisableIT_RXNE(uartHandle); 	// receive data interrupt
		LL_USART_DisableIT_ERROR(uartHandle); 	// error interrupt (Frame error, noise error, overrun error)
		rxState = ResultStatus::ready;

		return ResultStatus::ok;
	}





private:
	inline void ErrorInterrupt() {
		if(LL_USART_IsActiveFlag_PE(uartHandle) && LL_USART_IsEnabledIT_PE(uartHandle)) {
			CallError(Error::Parity);
		}

		if(LL_USART_IsActiveFlag_FE(uartHandle) && LL_USART_IsEnabledIT_ERROR(uartHandle)) {
			CallError(Error::Frame);
		}

		if(LL_USART_IsActiveFlag_NE(uartHandle) && LL_USART_IsEnabledIT_ERROR(uartHandle)) {
			CallError(Error::Noise);
		}

		if(LL_USART_IsActiveFlag_ORE(uartHandle) && (LL_USART_IsEnabledIT_ERROR(uartHandle) || LL_USART_IsEnabledIT_RXNE(uartHandle))) {
			CallError(Error::Overrun);
		}

		// A pending receive interrupt reads the data register, which clears the flags together with the status read. The flags raise
		// this interrupt only with RXNEIE or EIE set; then, without a pending read, they are cleared here so they do not raise it
		// again. With both off (a blocking Read() waits for the byte) they are left alone, because the clear reads the data register
		// and would take that byte.
		bool flagsRaiseInterrupt = LL_USART_IsEnabledIT_RXNE(uartHandle) || LL_USART_IsEnabledIT_ERROR(uartHandle);
		bool receiveReadPending = LL_USART_IsEnabledIT_RXNE(uartHandle) && LL_USART_IsActiveFlag_RXNE(uartHandle);
		if(flagsRaiseInterrupt && !receiveReadPending && AnyErrorFlag()) {
			LL_USART_ClearFlag_ORE(uartHandle);
		}
	}



	// PE, FE, NE and ORE. The LL ClearFlag call of ORE reads the data register, which clears all four flags.
	inline bool AnyErrorFlag() {
		return LL_USART_IsActiveFlag_PE(uartHandle) || LL_USART_IsActiveFlag_FE(uartHandle)
			|| LL_USART_IsActiveFlag_NE(uartHandle) || LL_USART_IsActiveFlag_ORE(uartHandle);
	}





	inline void ReceiveInterrupt() {
		if(!LL_USART_IsActiveFlag_RXNE(uartHandle) || !LL_USART_IsEnabledIT_RXNE(uartHandle)) {
			return;
		}

		uint8 mask = UARTReceiveMask(parameters.dataBits == DataBits::B7);
		lastRxData = LL_USART_ReceiveData8(uartHandle) & mask;

		if(continuousAsyncRxMode) {
			CallInterrupt(Irq::Rx);
			return;
		}

		*rxDataPointer++ = lastRxData;

		if (++rxDataCounter < rxDataNeed) {
			return;
		}

		LL_USART_DisableIT_PE(uartHandle); 		// parity error interrupt
		LL_USART_DisableIT_RXNE(uartHandle); 	// receive data interrupt
		LL_USART_DisableIT_ERROR(uartHandle); 	// error interrupt (Frame error, noise error, overrun error)

		rxState = ResultStatus::ready;

		CallInterrupt(Irq::Rx);
	}





	inline void TransmitInterrupt() {
		if(!LL_USART_IsActiveFlag_TXE(uartHandle) || !LL_USART_IsEnabledIT_TXE(uartHandle)) {
			return;
		}

		LL_USART_TransmitData8(uartHandle, *(uint8*)txDataPointer++);

		if (++txDataCounter < txDataNeed) {
			return;
		}

		LL_USART_DisableIT_TXE(uartHandle); 	// transmit register empty interrupt
		LL_USART_EnableIT_TC(uartHandle); 		// transmission complete interrupt
	}





	inline void EndTransmitInterrupt() {
		if(!LL_USART_IsActiveFlag_TC(uartHandle) || !LL_USART_IsEnabledIT_TC(uartHandle)) {
			return;
		}

		LL_USART_ClearFlag_TC(uartHandle); 		// transmission complete interrupt
		LL_USART_DisableIT_TC(uartHandle);		// transmission complete interrupt

		txState = ResultStatus::ready;

		CallInterrupt(Irq::Tx);
	}







private:
	constexpr uint32 CastWordLength(UARTWordLength value) const {
		switch (value) {
			case UARTWordLength::Bits8: return LL_USART_DATAWIDTH_8B;
			case UARTWordLength::Bits9: return LL_USART_DATAWIDTH_9B;
			default:
				// The 7-bit word is refused in Initialization() before this point.
				SystemAbort();
				return 0;
			break;
		}
	}



	constexpr uint32 CastStopBits() const {
		switch (parameters.stopBits) {
			case StopBits::B1: return LL_USART_STOPBITS_1;
			case StopBits::B2: return LL_USART_STOPBITS_2;
			default:
				SystemAbort();
				return 0;
			break;
		}
	}



	constexpr uint32 CastParity() const {
		switch (parameters.parity) {
			case Parity::None: return LL_USART_PARITY_NONE;
			case Parity::Even: return LL_USART_PARITY_EVEN;
			case Parity::Odd: return LL_USART_PARITY_ODD;
			default:
				SystemAbort();
				return 0;
			break;
		}
	}



	constexpr uint32 CastMode() const {
		switch (parameters.mode) {
			case Mode::Tx: return LL_USART_DIRECTION_TX;
			case Mode::Rx: return LL_USART_DIRECTION_RX;
			case Mode::TxRx: return LL_USART_DIRECTION_TX_RX;
			default:
				SystemAbort();
				return 0;
			break;
		}
	}



	constexpr uint32 CastFlowControl() const {
		switch (parameters.flowControl) {
			case FlowControl::None: return LL_USART_HWCONTROL_NONE;
			case FlowControl::Rts: return LL_USART_HWCONTROL_RTS;
			case FlowControl::Cts: return LL_USART_HWCONTROL_CTS;
			case FlowControl::RtsCts: return LL_USART_HWCONTROL_RTS_CTS;
			default:
				SystemAbort();
				return 0;
			break;
		}
	}

};
