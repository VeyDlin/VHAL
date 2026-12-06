#pragma once
#include <Adapter/UARTAdapter.h>
#include <Utilities/Time/Ticks.h>
#include <Adapter/Port/STM32/Common/UARTWordLength.h>


// UART (USART and LPUART) adapter for STM32G0 with the USART register block.
//
// Shared vector: USART3, USART4 and LPUART1 share USART3_4_LPUART1_IRQn. The application's handler for that vector calls
// IrqHandler() of every adapter on it. Each adapter reads the flags and the interrupt enables of its own USART only, so the
// call that belongs to another USART does nothing. No adapter needs to know which USART fired.
using AUART = class UARTAdapterG0;

class UARTAdapterG0: public UARTAdapter<USART_TypeDef> {
public:
	UARTAdapterG0() { }

	UARTAdapterG0(USART_TypeDef *uart):UARTAdapter(uart) {

	}


	~UARTAdapterG0() {
		if(peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}


	virtual void AbortReceive() override {
		LL_USART_DisableIT_RXNE(uartHandle);
		LL_USART_DisableIT_PE(uartHandle);
		LL_USART_DisableIT_ERROR(uartHandle);

		continuousAsyncRxMode = false;
		rxDataCounter = 0;
		rxDataNeed = 0;
		rxDataPointer = nullptr;
		rxState = ResultStatus::ready;
	}


	virtual void AbortTransmit() override {
		LL_USART_DisableIT_TXE(uartHandle);
		LL_USART_DisableIT_TC(uartHandle);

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


	// Turns the USART or the LPUART off. Both transfers are aborted first, with their interrupts disabled, then the instance is reset
	// alone through its own RCC reset bit: LL_LPUART_DeInit for an LPUART, LL_USART_DeInit for a USART. The other instances are not touched.
	virtual ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		AbortAll();

		if(ResetInstance() != ErrorStatus::SUCCESS) {
			return ResultStatus::error;
		}

		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}


protected:
	virtual ResultStatus Initialization() override {
		auto status = BeforeInitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		// The G0 USART has a 7-bit, an 8-bit and a 9-bit word, so every combination of data bits and parity is possible.
		UARTWordChoice word = ChooseUARTWordLength(parameters.dataBits == DataBits::B7, parameters.parity != Parity::None, true);

		LL_USART_InitTypeDef init = {
			.PrescalerValue = LL_USART_PRESCALER_DIV1,
			.BaudRate = parameters.baudRate,
			.DataWidth = CastWordLength(word.wordLength),
			.StopBits = CastStopBits(),
			.Parity = CastParity(),
			.TransferDirection = CastMode(),
			.HardwareFlowControl = CastFlowControl(),
			.OverSampling = CastOverSampling()
		};

		// LL_USART_Init leaves an enabled USART as it is, so a running port is disabled first.
		LL_USART_Disable(uartHandle);
		SystemAssert(LL_USART_Init(uartHandle, &init) == ErrorStatus::SUCCESS);

		LL_USART_SetTXFIFOThreshold(uartHandle, LL_USART_FIFOTHRESHOLD_1_8);
		LL_USART_SetRXFIFOThreshold(uartHandle, LL_USART_FIFOTHRESHOLD_1_8);
		LL_USART_DisableFIFO(uartHandle);
		LL_USART_ConfigAsyncMode(uartHandle);

		LL_USART_Enable(uartHandle);

		// Wait for the transmitter and the receiver that the mode enables. A receive-only port never sets TEACK.
		bool transmitterEnabled = parameters.mode != Mode::Rx;
		bool receiverEnabled = parameters.mode != Mode::Tx;
		uint32 tickStart = System::GetTick32();

		while((transmitterEnabled && !LL_USART_IsActiveFlag_TEACK(uartHandle)) || (receiverEnabled && !LL_USART_IsActiveFlag_REACK(uartHandle))) {
			if (Ticks::Exceeded(System::GetTick32(), tickStart, timeout)) {
				return ResultStatus::timeout;
			}
		}

		return AfterInitialization();
	}





	virtual inline ResultStatus WriteByteArray(uint8* buffer, uint32 size) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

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
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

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
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (txState != ResultStatus::ready) {
			return ResultStatus::busy;
		}

		txState = ResultStatus::busy;
		txDataPointer = buffer;
		txDataNeed = size;
		txDataCounter = 0;

		LL_USART_EnableIT_TXE(uartHandle);

		return ResultStatus::ok;
	}





	virtual inline ResultStatus ReadByteArrayAsync(uint8* buffer, uint32 size) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (rxState != ResultStatus::ready) {
			return ResultStatus::busy;
		}

		rxState = ResultStatus::busy;
		rxDataPointer = buffer;
		rxDataNeed = size;
		rxDataCounter = 0;

		ClearErrorFlags();

		LL_USART_EnableIT_PE(uartHandle);
		LL_USART_EnableIT_RXNE(uartHandle);
		LL_USART_EnableIT_ERROR(uartHandle);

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
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (rxState != ResultStatus::ready) {
			return ResultStatus::busy;
		}

		rxState = ResultStatus::busy;

		LL_USART_EnableIT_PE(uartHandle);
		LL_USART_EnableIT_RXNE(uartHandle);
		LL_USART_EnableIT_ERROR(uartHandle);

		return ResultStatus::ok;
	}





	virtual ResultStatus StopContinuousAsyncRxMode() override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if(!continuousAsyncRxMode) {
			return ResultStatus::notAvailable;
		}

		LL_USART_DisableIT_PE(uartHandle);
		LL_USART_DisableIT_RXNE(uartHandle);
		LL_USART_DisableIT_ERROR(uartHandle);
		rxState = ResultStatus::ready;

		return ResultStatus::ok;
	}





private:
	// IS_LPUART_INSTANCE is always false on a part without an LPUART, so the LPUART call exists only where the part has one.
	inline ErrorStatus ResetInstance() {
#if defined(LPUART1)
		if(IS_LPUART_INSTANCE(uartHandle)) {
			return LL_LPUART_DeInit(uartHandle);
		}
#endif

		return LL_USART_DeInit(uartHandle);
	}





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

		ClearErrorFlags();
	}



	// The flags are cleared through the ICR, so they do not wait for a data read. A flag set while the error interrupt is
	// off is cleared when the next asynchronous read starts, so it is not reported as a stale error.
	inline void ClearErrorFlags() {
		LL_USART_ClearFlag_PE(uartHandle);
		LL_USART_ClearFlag_FE(uartHandle);
		LL_USART_ClearFlag_NE(uartHandle);
		LL_USART_ClearFlag_ORE(uartHandle);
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

		LL_USART_DisableIT_PE(uartHandle);
		LL_USART_DisableIT_RXNE(uartHandle);
		LL_USART_DisableIT_ERROR(uartHandle);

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

		LL_USART_DisableIT_TXE(uartHandle);
		LL_USART_EnableIT_TC(uartHandle);
	}





	inline void EndTransmitInterrupt() {
		if(!LL_USART_IsActiveFlag_TC(uartHandle) || !LL_USART_IsEnabledIT_TC(uartHandle)) {
			return;
		}

		LL_USART_ClearFlag_TC(uartHandle);
		LL_USART_DisableIT_TC(uartHandle);

		txState = ResultStatus::ready;

		CallInterrupt(Irq::Tx);
	}







private:
	constexpr uint32 CastWordLength(UARTWordLength value) const {
		switch (value) {
			case UARTWordLength::Bits7: return LL_USART_DATAWIDTH_7B;
			case UARTWordLength::Bits8: return LL_USART_DATAWIDTH_8B;
			case UARTWordLength::Bits9: return LL_USART_DATAWIDTH_9B;
			default:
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



	constexpr uint32 CastOverSampling() const {
		switch (parameters.overSampling) {
			case OverSampling::B16: return LL_USART_OVERSAMPLING_16;
			case OverSampling::B8: return LL_USART_OVERSAMPLING_8;
			default:
				SystemAbort();
				return 0;
			break;
		}
	}

};
