#pragma once
#include <Adapter/SPIAdapter.h>
#include <Utilities/Time/Ticks.h>
#if defined(VHAL_STM32_F4_DMA)
	#include "DMAAdapterF4.h"
	#include <cstdint>
#endif



using ASPI = class SPIAdapterF4;


// SPI on the F4 peripheral. The BSP enables the instance clock before SetParameters() and forwards SPIx_IRQn to IrqHandler().
//
// Asynchronous reads run the clock: a read starts a transmit of dummy bytes (0xFF) with the receive, so a master gives the
// clock the slave needs. Abort functions stop the whole frame stream, both directions, because the two share one clock.
// Continuous receive is started with StartContinuousAsyncRxMode() and stopped with StopContinuousAsyncRxMode().
//
// Not supported: continuous transmit (SetContinuousAsyncTxMode), CRC, and transfers larger than 65535 bytes, which the base
// class counts in 16 bits.


class SPIAdapterF4: public SPIAdapter<SPI_TypeDef> {
private:
	// The base class counts transfers in 16 bits. A longer transfer is refused, not cut to its low 16 bits.
	virtual ResultStatus CheckSynchronousSize(uint64 bytes) override {
		if (bytes > maxCountedTransferSize) {
			return ResultStatus::outOfRange;
		}

		return ResultStatus::ok;
	}


	struct BaudRatePrescaler {
		uint32 value;
		uint16 prescaler;
	};



	// The timeout of one blocking transfer. Its tick is read by the first wait that finds its flag clear, so a transfer whose flags are
	// set at once reads no tick.
	struct BlockingTimeout {
		uint32 tickStart = 0;
		bool started = false;
	};



#if defined(VHAL_STM32_F4_DMA)
	// The two DMA2 streams of a full-duplex window and the state of the window armed before chip select falls. The receive stream
	// reads the data register into the receive buffer, and the transmit stream writes the transmit buffer into it.
	ADMA *txDma = nullptr;
	ADMA *rxDma = nullptr;
	bool windowArmed = false;
	uint8 *armedTransmit = nullptr;
	uint8 *armedReceive = nullptr;
	uint32 armedSize = 0;

	// The priority of both streams (0 low .. 3 very high). High keeps the window from waiting behind the other streams.
	static constexpr uint32 dmaPriority = 2;

	// The polls a DMA wait may take, computed at arm time so the window does not read the core clock. Set by ArmWriteRead.
	uint32 dmaPollBudget = 0;

	// The chip select of the window, driven by WriteReadWindow: low right before the requests are enabled, high right after BSY.
	// The pin is held untyped, with the function that sets it, so the header needs no GPIO type: SetWindowChipSelect fills both.
	void *windowChipSelect = nullptr;
	void (*windowChipSelectSet)(void *pin, bool high) = nullptr;
#endif



public:
	SPIAdapterF4() { }

	SPIAdapterF4(SPI_TypeDef *spi, uint32 busClock = 0):SPIAdapter(spi, busClock) {

	}


	~SPIAdapterF4() {
		if(peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}



	virtual void AbortReceive() override {
		AbortAllTransfers();
	}



	virtual void AbortTransmit() override {
		AbortAllTransfers();
	}



	// Errors are served before data, so an overrun is cleared before the receive handler looks at RXNE.
	virtual void IrqHandler() override {
		ErrorInterrupt();
		ReceiveInterrupt();
		TransmitInterrupt();
	}



	// Ends the frame stream of this SPI in both directions, then resets its own instance through its own RCC reset bit
	// (LL_SPI_DeInit). The chip select pin, the clock and the NVIC line are left to the BSP's afterPeripheryDeinitialization.
	// A failed reset returns error and leaves the state and the after-hook alone.
	virtual ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		AbortAll();
		continuousAsyncTxMode = false;
		enableContinuous = false;
		lastRxData = 0;

		if(LL_SPI_DeInit(spiHandle) != ErrorStatus::SUCCESS) {
			return ResultStatus::error;
		}

		clockHz = 0;
		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}



	// Parameters are only installed while the instance is idle. The base class would store them before Initialization()
	// refuses a busy instance, and an in-flight transfer would then run with settings it did not start with.
	virtual Result<uint32> SetParameters(Parameters val) override {
		if(txState != ResultStatus::ready || rxState != ResultStatus::ready) {
			return ResultStatus::busy;
		}

		return SPIAdapter::SetParameters(val);
	}




#if defined(VHAL_STM32_F4_DMA)
	// Gives the adapter its two streams for a full-duplex window: the receive stream and the transmit stream, both on the request of this
	// SPI (request, for SPI1 on the F411 channel 3, RM0383 Table 28). Each stream is configured here once, through its SetParameters():
	// peripheral to memory and memory to peripheral, 8-bit items, the data register fixed and the buffer incrementing. A null stream leaves
	// the adapter on the CPU path. busy while a window is armed.
	ResultStatus SetDMA(ADMA *transmitStream, ADMA *receiveStream, ADMA::DMAPeripheralOption request) {
		if (windowArmed) {
			return ResultStatus::busy;
		}

		if (transmitStream == nullptr || receiveStream == nullptr) {
			txDma = nullptr;
			rxDma = nullptr;
			return ResultStatus::ok;
		}

		ADMA::Parameters receive;
		receive.peripheral = request;
		receive.direction = ADMA::Direction::PeripheralToMemory;
		receive.addressMode = ADMA::AddressMode::FixedToIncrementing;
		receive.dataWidth = ADMA::DataWidth::B8;
		receive.priority = dmaPriority;
		receive.enableTransferCompleteIT = false;

		ADMA::Parameters transmit;
		transmit.peripheral = request;
		transmit.direction = ADMA::Direction::MemoryToPeripheral;
		transmit.addressMode = ADMA::AddressMode::IncrementingToFixed;
		transmit.dataWidth = ADMA::DataWidth::B8;
		transmit.priority = dmaPriority;
		transmit.enableTransferCompleteIT = false;

		ResultStatus status = receiveStream->SetParameters(receive);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = transmitStream->SetParameters(transmit);
		if (status != ResultStatus::ok) {
			return status;
		}

		// The data register is the peripheral address of both streams, and it does not change, so each stream keeps it from here on.
		uint8 *dataRegister = reinterpret_cast<uint8*>(static_cast<std::uintptr_t>(LL_SPI_DMA_GetRegAddr(spiHandle)));
		status = receiveStream->PrepareConfiguredTransfer(dataRegister);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = transmitStream->PrepareConfiguredTransfer(dataRegister);
		if (status != ResultStatus::ok) {
			return status;
		}

		rxDma = receiveStream;
		txDma = transmitStream;
		return ResultStatus::ok;
	}



	// Arms the window before chip select falls. The streams take the buffers and the count and are enabled, but no SPI request is set, so
	// no byte moves until WriteReadArray sets the requests (RM0383 20.3.9: a DMA request is issued only while its SPI enable is set). The
	// receive stream is armed first. Chip select is not touched. Returns busy while a stream of an earlier window still runs, and
	// notSupported when the adapter has no streams.
	ResultStatus ArmWriteRead(uint8 *transmitBuffer, uint8 *receiveBuffer, uint32 size) {
		if (txDma == nullptr || rxDma == nullptr) {
			return ResultStatus::notSupported;
		}

		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		// The streams were prepared by SetDMA, so the window start runs no stream checks. The count is 16 bits, one byte per item.
		if (size == 0) {
			return ResultStatus::invalidParameter;
		}

		if (size > 0xFFFFu) {
			return ResultStatus::outOfRange;
		}

		if (windowArmed || txState != ResultStatus::ready || rxState != ResultStatus::ready) {
			return ResultStatus::busy;
		}

		// The requests are cleared first, so a window never starts with a request left from the last one.
		LL_SPI_DisableDMAReq_TX(spiHandle);
		LL_SPI_DisableDMAReq_RX(spiHandle);

		rxDma->StartPreparedTransfer(receiveBuffer, size);
		txDma->StartPreparedTransfer(transmitBuffer, size);

		armedTransmit = transmitBuffer;
		armedReceive = receiveBuffer;
		armedSize = size;
		windowArmed = true;
		dmaPollBudget = PollBudget();
		return ResultStatus::ok;
	}



	// The pin that the window drives as its chip select, any type with SetState(bool). The bus does not drive it on the window path.
	template<typename Pin>
	void SetWindowChipSelect(Pin *pin) {
		windowChipSelect = pin;
		windowChipSelectSet = [](void *target, bool high) {
			static_cast<Pin*>(target)->SetState(high);
		};
	}


	// Runs an armed window with its chip select: low right before the requests are enabled, high right after BSY, on every path. Without a
	// pin the window is notSupported and no byte moves.
	ResultStatus WriteReadWindow(uint8 *transmitBuffer, uint8 *receiveBuffer, uint32 size) {
		if (windowChipSelect == nullptr) {
			return ResultStatus::notSupported;
		}

		windowChipSelectSet(windowChipSelect, false);
		ResultStatus status = WriteReadDma(transmitBuffer, receiveBuffer, size);
		windowChipSelectSet(windowChipSelect, true);
		return status;
	}



	// Clears both SPI request enables, after chip select has risen. The transmit request goes first, then the receive request.
	ResultStatus DisarmWriteRead() {
		LL_SPI_DisableDMAReq_TX(spiHandle);
		LL_SPI_DisableDMAReq_RX(spiHandle);
		windowArmed = false;
		return ResultStatus::ok;
	}
#endif





protected:
	virtual ResultStatus Initialization() override {
		ResultStatus status = BeforeInitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		LL_SPI_InitTypeDef init = {
			.TransferDirection = CastTransferDirection(),
			.Mode = CastMode(),
			.DataWidth = LL_SPI_DATAWIDTH_8BIT,
			.ClockPolarity = CastClockPolarity(),
			.ClockPhase = CastClockPhase(),
			.NSS = LL_SPI_NSS_SOFT,
			.BaudRate = baudRatePrescaler,
			.BitOrder = CastBitOrder(),
			.CRCCalculation = LL_SPI_CRCCALCULATION_DISABLE,
			.CRCPoly = 10
		};

		// LL_SPI_Init accepts only a disabled instance. The first SetParameters finds it disabled; a later one, a clock change,
		// finds it enabled, so it is disabled for the reconfiguration and enabled again below.
		LL_SPI_Disable(spiHandle);
		if(LL_SPI_Init(spiHandle, &init) != ErrorStatus::SUCCESS) {
			return ResultStatus::error;
		}

		LL_SPI_SetStandard(spiHandle, LL_SPI_PROTOCOL_MOTOROLA);

		// Enable SPI once during initialization
		LL_SPI_Enable(spiHandle);

		return AfterInitialization();
	}




	uint32 CalculatePrescaler() override {
		static const uint8 baudArraySize = 8;

		static const BaudRatePrescaler baudRatePrescalers[baudArraySize] = {
			{LL_SPI_BAUDRATEPRESCALER_DIV2, 	2},
			{LL_SPI_BAUDRATEPRESCALER_DIV4, 	4},
			{LL_SPI_BAUDRATEPRESCALER_DIV8, 	8},
			{LL_SPI_BAUDRATEPRESCALER_DIV16, 	16},
			{LL_SPI_BAUDRATEPRESCALER_DIV32, 	32},
			{LL_SPI_BAUDRATEPRESCALER_DIV64, 	64},
			{LL_SPI_BAUDRATEPRESCALER_DIV128, 	128},
			{LL_SPI_BAUDRATEPRESCALER_DIV256, 	256}
		};

		// The slowest prescaler is the fallback: it is installed, and the clock it gives is returned. With no bus clock the clock is
		// not known, and zero is returned.
		if(parameters.maxSpeedHz == 0 || inputBusClockHz == 0) {
			baudRatePrescaler = baudRatePrescalers[baudArraySize - 1].value;
			return inputBusClockHz / baudRatePrescalers[baudArraySize - 1].prescaler;
		}

		for (uint8 i = 0; i < baudArraySize; i++) {
			uint32 clock = inputBusClockHz / baudRatePrescalers[i].prescaler;

			if(clock <= parameters.maxSpeedHz) {
				baudRatePrescaler = baudRatePrescalers[i].value;
				return clock;
			}
		}

		baudRatePrescaler = baudRatePrescalers[baudArraySize - 1].value;
		return inputBusClockHz / baudRatePrescalers[baudArraySize - 1].prescaler;
	}




	virtual ResultStatus StartContinuousAsyncRxMode() {
		if (txState != ResultStatus::ready || rxState != ResultStatus::ready) {
			return ResultStatus::busy;
		}

		// The mode is set before the interrupts are enabled, so a byte that arrives at once takes the continuous path.
		continuousAsyncRxMode = true;
		rxState = ResultStatus::busy;
		txDataNeed = 0;
		txDataPointer = 0;
		txDataCounter = 0;

		LL_SPI_EnableIT_RXNE(spiHandle);
		LL_SPI_EnableIT_ERR(spiHandle);

		// SPI is already enabled during initialization

		return ResultStatus::ok;
	}





	// Stops the continuous receive only. A write in progress keeps its interrupts and state. Outside continuous receive there
	// is nothing to stop, and a one-shot read in progress is left alone.
	virtual ResultStatus StopContinuousAsyncRxMode() {
		if (!continuousAsyncRxMode) {
			return ResultStatus::ok;
		}

		uint32 primask = __get_PRIMASK();
		__disable_irq();
		LL_SPI_DisableIT_RXNE(spiHandle);
		rxState = ResultStatus::ready;
		rxDataPointer = nullptr;
		rxDataNeed = 0;
		rxDataCounter = 0;
		if (txState == ResultStatus::ready) {
			LL_SPI_DisableIT_ERR(spiHandle);
		}
		__set_PRIMASK(primask);

		return ResultStatus::ok;
	}





	inline virtual ResultStatus WriteByteArray(uint8 *buffer, uint32 size) override {
		if (txState != ResultStatus::ready) {
			return ResultStatus::busy;
		}

		txState = ResultStatus::busy;
		txDataNeed = static_cast<uint16>(size);
		txDataPointer = buffer;
		txDataCounter = 0;
		BlockingTimeout blocking;


		// SPI is already enabled during initialization


		if (parameters.mode == Mode::Slave || size == 1) {
			LL_SPI_TransmitData8(spiHandle, *txDataPointer++);
			txDataCounter++;
		}


		for (; txDataCounter < txDataNeed; txDataCounter++) {
			if (!WaitFor([this]() -> bool { return LL_SPI_IsActiveFlag_TXE(spiHandle); }, blocking)) {
				// Keep SPI enabled even on timeout
				txState = ResultStatus::ready;
				return ResultStatus::timeout;
			}

			LL_SPI_TransmitData8(spiHandle, *txDataPointer++);
		}


		// The last byte is still in the shift register when the loop ends. Wait for the bus to go idle, then discard the byte the
		// write phase received, so a following read starts with its own first byte and the chip select rises after the last clock.
		if (!WaitFor([this]() -> bool { return !LL_SPI_IsActiveFlag_BSY(spiHandle); }, blocking)) {
			// Keep SPI enabled even on timeout
			txState = ResultStatus::ready;
			return ResultStatus::timeout;
		}

		if (parameters.direction == Direction::TxRx) {
			if (LL_SPI_IsActiveFlag_RXNE(spiHandle)) {
				lastRxData = LL_SPI_ReceiveData8(spiHandle);
			}
			LL_SPI_ClearFlag_OVR(spiHandle);
		}

		// Keep SPI enabled between transfers
		txState = ResultStatus::ready;

		return ResultStatus::ok;
	}





	inline virtual ResultStatus ReadByteArray(uint8 *buffer, uint32 size) override {
		if (rxState != ResultStatus::ready) {
			return ResultStatus::busy;
		}

		rxState = ResultStatus::busy;
		rxDataNeed = static_cast<uint16>(size);
		rxDataPointer = buffer;
		BlockingTimeout blocking;


		// SPI is already enabled during initialization


		for (rxDataCounter = 0; rxDataCounter < rxDataNeed; rxDataCounter++) {
			// A master receives only while it clocks the bus, so each byte is sent as 0xFF before its reply is read. Exactly one byte is in
			// flight: the next 0xFF goes out only after the reply to the last one has been read. With a second byte in flight, a preemption
			// longer than one byte time (167 ns at 48 MHz) would overrun the receive register and lose a byte. The transmit register is empty
			// once the reply to the previous 0xFF has arrived, so only the first byte waits for TXE.
			if (parameters.mode == Mode::Master) {
				if (rxDataCounter == 0 && !WaitFor([this]() -> bool { return LL_SPI_IsActiveFlag_TXE(spiHandle); }, blocking)) {
					rxState = ResultStatus::ready;
					return ResultStatus::timeout;
				}

				LL_SPI_TransmitData8(spiHandle, 0xFF);
			}

			if (!WaitFor([this]() -> bool { return LL_SPI_IsActiveFlag_RXNE(spiHandle); }, blocking)) {
				// Keep SPI enabled even on timeout
				rxState = ResultStatus::ready;
				return ResultStatus::timeout;
			}

			lastRxData = LL_SPI_ReceiveData8(spiHandle);
			*rxDataPointer++ = lastRxData;
		}


		// The last byte may still be on the wire; wait for the bus to go idle before the caller raises the chip select.
		if (!WaitFor([this]() -> bool { return !LL_SPI_IsActiveFlag_BSY(spiHandle); }, blocking)) {
			// Keep SPI enabled even on timeout
			rxState = ResultStatus::ready;
			return ResultStatus::timeout;
		}

		// Keep SPI enabled between transfers
		rxState = ResultStatus::ready;

		return ResultStatus::ok;
	}





	inline virtual ResultStatus WriteReadByteArray(uint8 *txBuffer, uint8 *rxBuffer, uint32 size) override {
		if (txState != ResultStatus::ready || rxState != ResultStatus::ready) {
			return ResultStatus::busy;
		}

#if defined(VHAL_STM32_F4_DMA)
		// A master full-duplex transfer with both streams runs on the DMA. Without the streams it runs on the CPU, as before.
		if (txDma != nullptr && rxDma != nullptr && parameters.mode == Mode::Master && parameters.direction == Direction::TxRx) {
			return WriteReadDma(txBuffer, rxBuffer, size);
		}
#endif

		txState = ResultStatus::busy;
		txDataNeed = static_cast<uint16>(size);
		txDataPointer = txBuffer;
		txDataCounter = 0;

		rxState = ResultStatus::busy;
		rxDataNeed = static_cast<uint16>(size);
		rxDataPointer = rxBuffer;
		rxDataCounter = 0;
		uint32 tickStart = System::GetTick32();


		// SPI is already enabled during initialization


		if (parameters.mode == Mode::Slave || size == 1) {
			LL_SPI_TransmitData8(spiHandle, *txDataPointer++);
			txDataCounter++;
		}


		bool isTxAllowed = true;

		while (txDataCounter < txDataNeed || rxDataCounter < rxDataNeed) {
			if (LL_SPI_IsActiveFlag_TXE(spiHandle) && txDataCounter < txDataNeed && isTxAllowed) {
				LL_SPI_TransmitData8(spiHandle, *txDataPointer++);
				txDataCounter++;
				isTxAllowed = false;
			}

			if (LL_SPI_IsActiveFlag_RXNE(spiHandle) && rxDataCounter < rxDataNeed) {
				lastRxData = LL_SPI_ReceiveData8(spiHandle);
				*rxDataPointer++ = lastRxData;
				rxDataCounter++;
				isTxAllowed = true;
			}

			if (Ticks::Exceeded(System::GetTick32(), tickStart, timeout)) {
				// Keep SPI enabled even on timeout
				txState = ResultStatus::ready;
				rxState = ResultStatus::ready;
				return ResultStatus::timeout;
			}
		}


		if (parameters.direction == Direction::TxRx) {
			LL_SPI_ClearFlag_OVR(spiHandle);
		}

		// Keep SPI enabled between transfers

		txState = ResultStatus::ready;
		rxState = ResultStatus::ready;

		return ResultStatus::ok;
	}





	inline virtual ResultStatus WriteByteArrayAsync(uint8 *buffer, uint32 size) override {
		if (size == 0) {
			return ResultStatus::invalidParameter;
		}

		if (txState != ResultStatus::ready) {
			return ResultStatus::busy;
		}

		txState = ResultStatus::busy;
		txDataNeed = static_cast<uint16>(size);
		txDataPointer = buffer;
		txDataCounter = 0;

		LL_SPI_EnableIT_TXE(spiHandle);
		LL_SPI_EnableIT_ERR(spiHandle);

		// SPI is already enabled during initialization

		return ResultStatus::ok;
	}





	// Receives into the buffer and clocks out dummy bytes at the same time. The transmit counter follows the receive count,
	// and both directions are busy until each one has finished.
	inline virtual ResultStatus ReadByteArrayAsync(uint8 *buffer, uint32 size) override {
		if (size == 0) {
			return ResultStatus::invalidParameter;
		}

		if (rxState != ResultStatus::ready || txState != ResultStatus::ready) {
			return ResultStatus::busy;
		}

		rxState = ResultStatus::busy;
		rxDataNeed = static_cast<uint16>(size);
		rxDataCounter = 0;
		rxDataPointer = buffer;

		txState = ResultStatus::busy;
		txDataNeed = static_cast<uint16>(size);
		txDataCounter = 0;
		txDataPointer = nullptr;

		LL_SPI_EnableIT_RXNE(spiHandle);
		LL_SPI_EnableIT_TXE(spiHandle);
		LL_SPI_EnableIT_ERR(spiHandle);

		if(!LL_SPI_IsEnabled(spiHandle)) {
			LL_SPI_Enable(spiHandle);
		}

		return ResultStatus::ok;
	}





	inline virtual ResultStatus WriteReadByteArrayAsync(uint8 *txBuffer, uint8 *rxBuffer, uint32 size) override {
		if (size == 0) {
			return ResultStatus::invalidParameter;
		}

		if (txState != ResultStatus::ready || rxState != ResultStatus::ready) {
			return ResultStatus::busy;
		}

		txState = ResultStatus::busy;
		txDataNeed = static_cast<uint16>(size);
		txDataPointer = txBuffer;
		txDataCounter = 0;

		rxState = ResultStatus::busy;
		rxDataNeed = static_cast<uint16>(size);
		rxDataPointer = rxBuffer;
		rxDataCounter = 0;

		LL_SPI_EnableIT_TXE(spiHandle);
		LL_SPI_EnableIT_RXNE(spiHandle);
		LL_SPI_EnableIT_ERR(spiHandle);

		if(!LL_SPI_IsEnabled(spiHandle)) {
			LL_SPI_Enable(spiHandle);
		}

		return ResultStatus::ok;
	}





private:
	// Waits until the condition holds, or until the timeout of the transfer runs out. The first check runs without a tick read; the tick
	// is read only when it finds the condition false. blocking is shared by the waits of one transfer, so they all count from the same
	// tick. Returns false on timeout.
	template<typename Condition>
	inline bool WaitFor(Condition condition, BlockingTimeout& blocking) {
		if (condition()) {
			return true;
		}

		if (!blocking.started) {
			blocking.tickStart = System::GetTick32();
			blocking.started = true;
		}

		while (!condition()) {
			if (Ticks::Exceeded(System::GetTick32(), blocking.tickStart, timeout)) {
				return false;
			}
		}

		return true;
	}



#if defined(VHAL_STM32_F4_DMA)
	// The full-duplex window of the DMA. An armed window starts here: the receive request is set, then the transmit request (RM0383
	// 20.3.9, Figures 205 and 206). The waits run by poll budget, not by the tick, because a window runs with interrupts masked and the
	// tick does not advance then. The window ends with the receive stream's transfer-complete flag, then TXE, then BSY (20.3.9). A window
	// that was not armed is armed here first, which is correct but puts the stream start inside chip select.
	ResultStatus WriteReadDma(uint8 *txBuffer, uint8 *rxBuffer, uint32 size) {
		if (!windowArmed || armedTransmit != txBuffer || armedReceive != rxBuffer || armedSize != size) {
			ResultStatus armStatus = ArmWriteRead(txBuffer, rxBuffer, size);
			if (armStatus != ResultStatus::ok) {
				return armStatus;
			}
		}

		windowArmed = false;
		uint32 budget = dmaPollBudget;

		// The receive request goes first, so the receive stream is ready before the first byte it takes.
		LL_SPI_EnableDMAReq_RX(spiHandle);
		LL_SPI_EnableDMAReq_TX(spiHandle);

		// The wait ends at the receive stream's transfer-complete flag or at one of its error flags. The error flags are read in the loop
		// too, so an error that stops the stream before its last byte ends the window at once rather than at the poll budget.
		bool received = WaitPolled([this]() -> bool { return rxDma->IsTransferCompletePolled() || rxDma->HasErrorPolled(); }, budget);
		if (rxDma->HasErrorPolled()) {
			AbortDma();
			return ResultStatus::error;
		}

		if (!received) {
			AbortDma();
			return ResultStatus::timeout;
		}

		if (!WaitPolled([this]() -> bool { return LL_SPI_IsActiveFlag_TXE(spiHandle); }, budget)) {
			AbortDma();
			return ResultStatus::timeout;
		}

		if (!WaitPolled([this]() -> bool { return !LL_SPI_IsActiveFlag_BSY(spiHandle); }, budget)) {
			AbortDma();
			return ResultStatus::timeout;
		}

		return ResultStatus::ok;
	}



	// Ends a failed window: both requests are cleared and both streams are stopped. Chip select is released by the caller.
	void AbortDma() {
		LL_SPI_DisableDMAReq_TX(spiHandle);
		LL_SPI_DisableDMAReq_RX(spiHandle);
		(void)txDma->Stop();
		(void)rxDma->Stop();
	}



	// The polls a DMA wait may take: the timeout in milliseconds times the core clock in kHz. Each poll takes at least one core cycle, so
	// the budget spans at least the timeout.
	uint32 PollBudget() const {
		uint64 polls = static_cast<uint64>(timeout) * (System::GetCoreClock() / 1000u);
		return polls > 0xFFFFFFFFu ? 0xFFFFFFFFu : static_cast<uint32>(polls);
	}



	// Waits for the condition for at most budget polls, with no tick read. The condition is checked once more at the end.
	template<typename Condition>
	inline bool WaitPolled(Condition condition, uint32 budget) {
		for (uint32 polls = 0; polls < budget; polls++) {
			if (condition()) {
				return true;
			}
		}

		return condition();
	}
#endif



	// Reads and clears the error flags. Each flag is reported when its error interrupt is enabled. The flags are cleared
	// either way, so a flag left set cannot block the receive handler.
	inline void ErrorInterrupt() {
		bool errorInterruptEnabled = LL_SPI_IsEnabledIT_ERR(spiHandle);

		if(LL_SPI_IsActiveFlag_MODF(spiHandle)) {
			// LL_SPI_ClearFlag_MODF clears SPE as well, so the instance is enabled again or it stays silent for good.
			LL_SPI_ClearFlag_MODF(spiHandle);
			LL_SPI_Enable(spiHandle);

			if(errorInterruptEnabled) {
				CallError(Error::ModeFault);
			}
		}

		if(LL_SPI_IsActiveFlag_FRE(spiHandle)) {
			LL_SPI_ClearFlag_FRE(spiHandle);

			if(errorInterruptEnabled) {
				CallError(Error::FrameFormat);
			}
		}

		// An overrun is a fault only while a receive waits for its byte. A write does not read the receive register, so the
		// overrun it causes is expected. The flag is cleared either way.
		if(LL_SPI_IsActiveFlag_OVR(spiHandle)) {
			LL_SPI_ClearFlag_OVR(spiHandle);

			if(errorInterruptEnabled && rxState == ResultStatus::busy) {
				CallError(Error::Overrun);
			}
		}

		// CRC is not enabled by Initialization(), so this flag cannot be raised. Clearing it keeps a stray flag from
		// holding the error interrupt. The base error enum has no CRC entry, so it is not reported.
		if(LL_SPI_IsActiveFlag_CRCERR(spiHandle)) {
			LL_SPI_ClearFlag_CRCERR(spiHandle);
		}
	}



	inline void ReceiveInterrupt() {
		if (LL_SPI_IsActiveFlag_OVR(spiHandle) || !LL_SPI_IsActiveFlag_RXNE(spiHandle) || !LL_SPI_IsEnabledIT_RXNE(spiHandle)) {
			return;
		}

		lastRxData = LL_SPI_ReceiveData8(spiHandle);

		if(continuousAsyncRxMode) {
			CallInterrupt(Irq::Rx);
			return;
		}

		*rxDataPointer++ = lastRxData;

		if (++rxDataCounter < rxDataNeed) {
			return;
		}

		if(txState == ResultStatus::ready) {
			LL_SPI_DisableIT_ERR(spiHandle);
		}
		LL_SPI_DisableIT_RXNE(spiHandle);

		rxState = ResultStatus::ready;

		CallInterrupt(Irq::Rx);
	}



	// A transmit with no data pointer is the clock of a read: it sends dummy bytes and reports no Tx event.
	inline void TransmitInterrupt() {
		if (!LL_SPI_IsEnabledIT_TXE(spiHandle) || !LL_SPI_IsActiveFlag_TXE(spiHandle)) {
			return;
		}

		if(continuousAsyncTxMode) {
			SystemAbort(); // TODO: continuous
			return;
		}

		bool isDummy = txDataPointer == nullptr;
		uint8 frame = 0xFF;

		if(!isDummy) {
			frame = *txDataPointer;
			txDataPointer++;
		}

		LL_SPI_TransmitData8(spiHandle, frame);

		if (++txDataCounter < txDataNeed) {
			return;
		}

		if(rxState == ResultStatus::ready) {
			LL_SPI_DisableIT_ERR(spiHandle);
		}
		LL_SPI_DisableIT_TXE(spiHandle);

		txState = ResultStatus::ready;

		if(!isDummy) {
			CallInterrupt(Irq::Tx);
		}
	}



	// Stops both directions and clears their state. Interrupts are masked while the state changes, so an interrupt cannot
	// finish the transfer after the caller has aborted it.
	void StopAsyncState() {
		LL_SPI_DisableIT_TXE(spiHandle);
		LL_SPI_DisableIT_RXNE(spiHandle);
		LL_SPI_DisableIT_ERR(spiHandle);

		txState = ResultStatus::ready;
		txDataPointer = nullptr;
		txDataNeed = 0;
		txDataCounter = 0;

		rxState = ResultStatus::ready;
		rxDataPointer = nullptr;
		rxDataNeed = 0;
		rxDataCounter = 0;

		continuousAsyncRxMode = false;
	}



	// A frame on the wire finishes first, then its byte is dropped and the error flags are cleared, so the next transfer
	// does not start with a stale byte.
	void AbortAllTransfers() {
		uint32 primask = __get_PRIMASK();
		__disable_irq();
		StopAsyncState();
		__set_PRIMASK(primask);

		uint32 tickStart = System::GetTick32();
		while(LL_SPI_IsActiveFlag_BSY(spiHandle)) {
			if (Ticks::Exceeded(System::GetTick32(), tickStart, timeout)) {
				break;
			}
		}

		if(LL_SPI_IsActiveFlag_RXNE(spiHandle)) {
			lastRxData = LL_SPI_ReceiveData8(spiHandle);
		}

		if(LL_SPI_IsActiveFlag_OVR(spiHandle)) {
			LL_SPI_ClearFlag_OVR(spiHandle);
		}

		ChipSelect(false);
	}



	constexpr uint32 CastTransferDirection() const {
		switch (parameters.direction) {
			case Direction::Tx: return LL_SPI_HALF_DUPLEX_TX;
			case Direction::Rx: return LL_SPI_HALF_DUPLEX_RX;
			case Direction::TxRx: return LL_SPI_FULL_DUPLEX;
		}
		SystemAbort();
		return 0;
	}


	constexpr uint32 CastMode() const {
		switch (parameters.mode) {
			case Mode::Master: return LL_SPI_MODE_MASTER;
			case Mode::Slave: return LL_SPI_MODE_SLAVE;
		}
		SystemAbort();
		return 0;
	}


	constexpr uint32 CastClockPolarity() const {
		switch (parameters.clockPolarity) {
			case ClockPolarity::High: return LL_SPI_POLARITY_HIGH;
			case ClockPolarity::Low: return LL_SPI_POLARITY_LOW;
		}
		SystemAbort();
		return 0;
	}


	constexpr uint32 CastClockPhase() const {
		switch (parameters.clockPhase) {
			case ClockPhase::Edge1: return LL_SPI_PHASE_1EDGE;
			case ClockPhase::Edge2: return LL_SPI_PHASE_2EDGE;
		}
		SystemAbort();
		return 0;
	}


	constexpr uint32 CastBitOrder() const {
		switch (parameters.firstBit) {
			case FirstBit::LSB: return LL_SPI_LSB_FIRST;
			case FirstBit::MSB: return LL_SPI_MSB_FIRST;
		}
		SystemAbort();
		return 0;
	}


};

