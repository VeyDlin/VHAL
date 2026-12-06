#pragma once
// I2S on the STM32F1 (RM0008 section 25). The I2S block is the SPI2 or SPI3 block in I2S mode, so the instance is the same one the
// SPI adapter uses. This adapter drives the I2S registers and the prescaler, and it never touches the RCC clock tree.
//
// What the BSP must do:
//  - Enable the bus clock of the instance (RCC_APB1ENR SPI2EN or SPI3EN) before SetParameters(). The adapter does not check it, as
//    the F1 SPI adapter does not.
//  - Choose the I2S clock in RCC, and pass its frequency in hertz as busClockHz. On the high-density parts that is the system clock.
//    On the connectivity line the BSP may use PLL3 through RCC_CFGR2 (I2S2SRC, I2S3SRC) instead. The adapter does not choose the
//    source: it has no RCC access, and PLL3 does not exist on the high-density parts. Master mode needs the clock; slave mode
//    accepts 0.
//  - Route SCK, WS, SD and MCK to the instance through AFIO. The F1 has no alternate-function numbers, so the pins are chosen by
//    the remap bits and the GPIO adapter's mode.
//  - Enable the SPI2 or SPI3 interrupt in the NVIC and call IrqHandler() from that handler.
//  - Do not run the SPI adapter on the same instance while this adapter is configured. The two share the block. Each adapter
//    refuses to start while the other one holds it: this adapter refuses while the SPI block is enabled in SPI mode, and the SPI
//    adapter refuses while the I2SMOD bit is set. Neither refusal is undone by the other adapter's Initialization.
//
// Data model: buffers are arrays of 16-bit words and size counts words, as the I2SAdapter contract requires. Every word is one
// DR access. A 16-bit sample is one word. A 24-bit or 32-bit sample is two consecutive words, sent in buffer order. Async and
// circular transfers need size to cover whole frames in both halves: a multiple of twice the frame word count (4 words for 16-bit
// data, 8 for 24/32-bit data). Sync transfers have no such requirement.
//
// Not supported: Direction::TxRx (the F1 has no I2Sext block, so there is no full duplex), Standard::PDM (no PDM block on the F1),
// TDM and mono (the I2S block always carries two channels), and the DMA requests (the adapter is interrupt driven, as the F4 one).
// The errata refusals and limits are listed in I2SAdapterF1.md.


#include <Adapter/I2SAdapter.h>
#include <Utilities/Time/Ticks.h>


// Adapter.h includes this file only under VHAL_STM32_F1_I2S and SPI_I2S_SUPPORT, which the high-density and connectivity parts
// define in their CMSIS headers. The F1 parts without the I2S block do not get this adapter.
using AI2S = class I2SAdapterF1;


class I2SAdapterF1: public I2SAdapter<SPI_TypeDef> {
public:
	struct ClockSource {
		// The kernel clock is chosen by the BSP in RCC and reaches the adapter through busClockHz. This option exists so
		// portable code that names a clock source still compiles.
		static inline constexpr ClockSourceOption Default { 0 };
	};

	struct SlotCount {
		// The I2S block carries exactly two channels. 0 (left unset) is accepted and means the same as 2.
		static inline constexpr SlotCountOption S2 { 2 };
	};

	struct Slot {
		static inline constexpr SlotOption Stereo { (1u << 0) | (1u << 1) };
	};


private:
	uint16 *txBuffer = nullptr;
	uint32 txLength = 0;
	volatile uint32 txPosition = 0;
	bool txCircular = false;
	volatile ResultStatus txState = ResultStatus::ready;
	uint16 *rxBuffer = nullptr;
	uint32 rxLength = 0;
	volatile uint32 rxPosition = 0;
	bool rxCircular = false;
	volatile ResultStatus rxState = ResultStatus::ready;
	// Set once Initialization has written the hardware. From then on the hardware runs the requested configuration.
	bool hardwareConfigured = false;


public:
	I2SAdapterF1() {
		i2sHandle = nullptr;
	}


	I2SAdapterF1(SPI_TypeDef *i2s, uint32 busClockHz = 0): I2SAdapter(i2s, busClockHz) { }


	~I2SAdapterF1() {
		if(peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}


	// The base class stores the request before Initialization validates it. A rejected request must not stay in
	// GetParameters() while the hardware keeps the previous configuration, so the previous set is restored. Once the
	// hardware has been reconfigured the new set stays, even if the AfterInitialization hook then fails.
	ResultStatus SetParameters(Parameters val) override {
		Parameters previous = parameters;
		ResultStatus status = I2SAdapter<SPI_TypeDef>::SetParameters(val);
		if (status != ResultStatus::ok && !hardwareConfigured) {
			parameters = previous;
		}
		return status;
	}


	// Sync
	ResultStatus Transmit(uint16 *buffer, uint32 size) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (i2sHandle == nullptr) {
			return ResultStatus::notReady;
		}
		if (parameters.direction != Direction::Tx) {
			return ResultStatus::notSupported;
		}
		if (buffer == nullptr) {
			return ResultStatus::invalidParameter;
		}
		if (txState != ResultStatus::ready) {
			return ResultStatus::busy;
		}

		EnsureEnabled();

		uint32 tickStart = System::GetTick32();
		for (uint32 i = 0; i < size; i++) {
			while (!LL_I2S_IsActiveFlag_TXE(i2sHandle)) {
				if (Ticks::Exceeded(System::GetTick32(), tickStart, timeout)) {
					return ResultStatus::timeout;
				}
			}
			LL_I2S_TransmitData16(i2sHandle, buffer[i]);
		}

		return WaitTransmitIdle();
	}


	ResultStatus Receive(uint16 *buffer, uint32 size) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (i2sHandle == nullptr) {
			return ResultStatus::notReady;
		}
		if (parameters.direction != Direction::Rx) {
			return ResultStatus::notSupported;
		}
		if (buffer == nullptr) {
			return ResultStatus::invalidParameter;
		}
		if (rxState != ResultStatus::ready) {
			return ResultStatus::busy;
		}

		EnsureEnabled();

		uint32 tickStart = System::GetTick32();
		for (uint32 i = 0; i < size; i++) {
			while (!LL_I2S_IsActiveFlag_RXNE(i2sHandle)) {
				if (Ticks::Exceeded(System::GetTick32(), tickStart, timeout)) {
					return ResultStatus::timeout;
				}
			}

			// The sync path does not enable the error interrupt, so an overrun is reported here. The word just read is
			// stale and one word was lost. Clearing the flag reads DR and SR, which releases the block.
			if (LL_I2S_IsActiveFlag_OVR(i2sHandle)) {
				LL_I2S_ClearFlag_OVR(i2sHandle);
				return ResultStatus::error;
			}
			buffer[i] = LL_I2S_ReceiveData16(i2sHandle);
		}

		return ResultStatus::ok;
	}


	ResultStatus TransmitReceive(uint16 *, uint16 *, uint32) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return ResultStatus::notSupported;
	}


	// Async (interrupt-driven)
	ResultStatus TransmitAsync(uint16 *buffer, uint32 size) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return StartTransmit(buffer, size, false);
	}


	ResultStatus ReceiveAsync(uint16 *buffer, uint32 size) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return StartReceive(buffer, size, false);
	}


	ResultStatus TransmitReceiveAsync(uint16 *, uint16 *, uint32) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return ResultStatus::notSupported;
	}


	// Circular (continuous streaming, the ISR wraps the buffer until the matching Stop call)
	ResultStatus TransmitCircular(uint16 *buffer, uint32 size) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return StartTransmit(buffer, size, true);
	}


	ResultStatus ReceiveCircular(uint16 *buffer, uint32 size) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return StartReceive(buffer, size, true);
	}


	// Control
	// Blocks until the shift register has drained, so it must not be called from onInterrupt or onError: the wait would
	// spin inside the interrupt.
	ResultStatus StopTransmit() override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (i2sHandle == nullptr) {
			return ResultStatus::notReady;
		}
		if (parameters.direction != Direction::Tx) {
			return ResultStatus::notSupported;
		}

		ResetTransfers();
		ResultStatus status = WaitTransmitIdle();

		// The block carries one direction, so stopping the transmitter stops the whole I2S block.
		LL_I2S_Disable(i2sHandle);
		return status;
	}


	ResultStatus StopReceive() override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (i2sHandle == nullptr) {
			return ResultStatus::notReady;
		}
		if (parameters.direction != Direction::Rx) {
			return ResultStatus::notSupported;
		}

		ResetTransfers();
		LL_I2S_Disable(i2sHandle);
		return ResultStatus::ok;
	}


	// Ends the transfers of both directions, then resets the SPI block of this I2S through LL_I2S_DeInit, which pulses only that
	// block's own RCC reset bit. A block that is enabled in SPI mode belongs to the SPI adapter and is refused with busy. The
	// clock, the pins and the NVIC line are left to the BSP's afterPeripheryDeinitialization. A failed reset returns error and
	// leaves the state and the after-hook alone.
	ResultStatus Deinitialization() override {
		if(i2sHandle == nullptr) {
			return ResultStatus::notReady;
		}

		if(IsSpiBlockInUse()) {
			return ResultStatus::busy;
		}

		ResultStatus status = BeforeDeinitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		ResetTransfers();
		LL_I2S_Disable(i2sHandle);

		if(LL_I2S_DeInit(i2sHandle) != ErrorStatus::SUCCESS) {
			return ResultStatus::error;
		}

		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}



	void IrqHandler() override {
		ErrorInterrupt();
		TransmitInterrupt();
		ReceiveInterrupt();
	}


protected:
	ResultStatus Initialization() override {
		hardwareConfigured = false;

		ResultStatus status = BeforeInitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		status = ValidateParameters();
		if (status != ResultStatus::ok) {
			return status;
		}

		if (parameters.mode == Mode::Master && inputBusClockHz == 0) {
			return ResultStatus::notReady;
		}

		// An enabled SPI block in SPI mode belongs to the SPI adapter. Its enable bit is SPE, and I2SMOD is clear in SPI mode.
		if (IsSpiBlockInUse()) {
			return ResultStatus::busy;
		}

		// The prescaler is derived before the block is stopped, so a rejected rate leaves the running configuration intact.
		uint32 linearPrescaler = 2;
		uint32 parityPrescaler = LL_I2S_PRESCALER_PARITY_EVEN;
		if (parameters.mode == Mode::Master) {
			uint32 divider = 0;
			status = CalculateDivider(divider);
			if (status != ResultStatus::ok) {
				return status;
			}

			linearPrescaler = divider / 2;
			parityPrescaler = (divider % 2 != 0) ? LL_I2S_PRESCALER_PARITY_ODD : LL_I2S_PRESCALER_PARITY_EVEN;
		}

		// Reconfiguring would drop a transfer in flight without any callback, so refuse. The caller stops it first.
		if (txState != ResultStatus::ready || rxState != ResultStatus::ready) {
			return ResultStatus::busy;
		}

		// The I2S configuration may only change while the block is disabled.
		ResetTransfers();
		LL_I2S_Disable(i2sHandle);

		LL_I2S_SetTransferMode(i2sHandle, CastMode());
		LL_I2S_SetStandard(i2sHandle, CastStandard());
		LL_I2S_SetDataFormat(i2sHandle, CastDataFormat());
		LL_I2S_SetClockPolarity(i2sHandle, CastClockPolarity());
		LL_I2S_SetPrescalerLinear(i2sHandle, static_cast<uint8>(linearPrescaler));
		LL_I2S_SetPrescalerParity(i2sHandle, parityPrescaler);

		// MCK is driven by the master only, so a slave leaves the pin alone.
		if (parameters.mode == Mode::Master && parameters.mclkOutput) {
			LL_I2S_EnableMasterClock(i2sHandle);
		} else {
			LL_I2S_DisableMasterClock(i2sHandle);
		}

		// Enabled once here, like the SPI port, so the bit clock keeps running between transfers.
		LL_I2S_Enable(i2sHandle);

		hardwareConfigured = true;
		return AfterInitialization();
	}


private:
	ResultStatus StartTransmit(uint16 *buffer, uint32 size, bool circular) {
		if (i2sHandle == nullptr) {
			return ResultStatus::notReady;
		}
		if (parameters.direction != Direction::Tx) {
			return ResultStatus::notSupported;
		}
		if (buffer == nullptr || size == 0) {
			return ResultStatus::invalidParameter;
		}
		if (size % (2 * FrameWords()) != 0) {
			return ResultStatus::invalidParameter;
		}
		if (txState != ResultStatus::ready) {
			return ResultStatus::busy;
		}

		EnsureEnabled();

		txBuffer = buffer;
		txLength = size;
		txPosition = 0;
		txCircular = circular;
		txState = ResultStatus::busy;

		// The ISR reads the transfer fields without a lock. The barrier makes the stores above visible before the
		// interrupts are enabled, so the ISR never sees a half-configured transfer.
		__DMB();
		LL_I2S_EnableIT_ERR(i2sHandle);
		LL_I2S_EnableIT_TXE(i2sHandle);
		return ResultStatus::ok;
	}


	ResultStatus StartReceive(uint16 *buffer, uint32 size, bool circular) {
		if (i2sHandle == nullptr) {
			return ResultStatus::notReady;
		}
		if (parameters.direction != Direction::Rx) {
			return ResultStatus::notSupported;
		}
		if (buffer == nullptr || size == 0) {
			return ResultStatus::invalidParameter;
		}
		if (size % (2 * FrameWords()) != 0) {
			return ResultStatus::invalidParameter;
		}
		if (rxState != ResultStatus::ready) {
			return ResultStatus::busy;
		}

		EnsureEnabled();

		rxBuffer = buffer;
		rxLength = size;
		rxPosition = 0;
		rxCircular = circular;
		rxState = ResultStatus::busy;

		// Same publication barrier as StartTransmit.
		__DMB();
		LL_I2S_EnableIT_ERR(i2sHandle);
		LL_I2S_EnableIT_RXNE(i2sHandle);
		return ResultStatus::ok;
	}


	void ResetTransfers() {
		LL_I2S_DisableIT_TXE(i2sHandle);
		LL_I2S_DisableIT_RXNE(i2sHandle);
		LL_I2S_DisableIT_ERR(i2sHandle);

		txState = ResultStatus::ready;
		rxState = ResultStatus::ready;
		txCircular = false;
		rxCircular = false;
	}


	void EnsureEnabled() {
		if (!LL_I2S_IsEnabled(i2sHandle)) {
			LL_I2S_Enable(i2sHandle);
		}
	}


	// Waits until the last written word has left the shift register. Nothing to wait for when the block is off.
	ResultStatus WaitTransmitIdle() {
		if (!LL_I2S_IsEnabled(i2sHandle)) {
			return ResultStatus::ok;
		}

		uint32 tickStart = System::GetTick32();
		while (!LL_I2S_IsActiveFlag_TXE(i2sHandle)) {
			if (Ticks::Exceeded(System::GetTick32(), tickStart, timeout)) {
				return ResultStatus::timeout;
			}
		}
		while (LL_I2S_IsActiveFlag_BSY(i2sHandle)) {
			if (Ticks::Exceeded(System::GetTick32(), tickStart, timeout)) {
				return ResultStatus::timeout;
			}
		}
		return ResultStatus::ok;
	}


	// The F1 has no frame-format error flag for I2S, so only underrun and overrun are reported.
	void ErrorInterrupt() {
		if (!LL_I2S_IsEnabledIT_ERR(i2sHandle)) {
			return;
		}

		if (LL_I2S_IsActiveFlag_UDR(i2sHandle)) {
			LL_I2S_ClearFlag_UDR(i2sHandle);
			CallError(Error::Underrun);
		}
		if (LL_I2S_IsActiveFlag_OVR(i2sHandle)) {
			LL_I2S_ClearFlag_OVR(i2sHandle);
			CallError(Error::Overrun);
		}
	}


	void TransmitInterrupt() {
		if (!LL_I2S_IsEnabledIT_TXE(i2sHandle) || !LL_I2S_IsActiveFlag_TXE(i2sHandle)) {
			return;
		}

		// Every word is already written; the last one is in the shift register. Completion waits until the bit clock is
		// idle, so a consumer that stops or reconfigures in TxComplete cannot cut the final frame. TXE stays high while
		// the block is empty, so this interrupt fires again until BSY clears.
		if (txPosition >= txLength) {
			if (LL_I2S_IsActiveFlag_BSY(i2sHandle)) {
				return;
			}

			LL_I2S_DisableIT_TXE(i2sHandle);
			LL_I2S_DisableIT_ERR(i2sHandle);
			txState = ResultStatus::ready;
			CallInterrupt(Irq::TxComplete);
			return;
		}

		LL_I2S_TransmitData16(i2sHandle, txBuffer[txPosition]);
		txPosition = txPosition + 1;

		// The half-way notice lets the consumer refill the half that has just been sent while the other one plays.
		if (txPosition == txLength / 2) {
			CallInterrupt(Irq::TxHalfComplete);
		}

		if (txPosition < txLength) {
			return;
		}

		// Non-circular: the last word is written, and completion is handled on the next entry once BSY clears.
		// Circular: TxComplete fires when the last buffer word is written, while that word still shifts out. The
		// callback must not stop or reconfigure the block.
		if (txCircular) {
			txPosition = 0;
			CallInterrupt(Irq::TxComplete);
		}
	}


	void ReceiveInterrupt() {
		if (!LL_I2S_IsEnabledIT_RXNE(i2sHandle) || !LL_I2S_IsActiveFlag_RXNE(i2sHandle)) {
			return;
		}

		rxBuffer[rxPosition] = LL_I2S_ReceiveData16(i2sHandle);
		rxPosition = rxPosition + 1;

		if (rxPosition == rxLength / 2) {
			CallInterrupt(Irq::RxHalfComplete);
		}

		if (rxPosition < rxLength) {
			return;
		}

		if (rxCircular) {
			rxPosition = 0;
			CallInterrupt(Irq::RxComplete);
			return;
		}

		LL_I2S_DisableIT_RXNE(i2sHandle);
		LL_I2S_DisableIT_ERR(i2sHandle);
		rxState = ResultStatus::ready;
		CallInterrupt(Irq::RxComplete);
	}


	// True while the SPI block is enabled in SPI mode. I2SMOD clear with SPE set is SPI mode.
	bool IsSpiBlockInUse() const {
		return (i2sHandle->CR1 & SPI_CR1_SPE) != 0 && (i2sHandle->I2SCFGR & SPI_I2SCFGR_I2SMOD) == 0;
	}


	ResultStatus ValidateParameters() const {
		if (!IS_I2S_ALL_INSTANCE(i2sHandle)) {
			return ResultStatus::notSupported;
		}
		if (parameters.standard == Standard::PDM) {
			return ResultStatus::notSupported;
		}
		if (parameters.direction == Direction::TxRx) {
			return ResultStatus::notSupported;
		}
		if (parameters.slotCount.Get() != 0 && parameters.slotCount.Get() != SlotCount::S2.Get()) {
			return ResultStatus::notSupported;
		}
		if (parameters.activeSlots.Get() != 0 && parameters.activeSlots.Get() != Slot::Stereo.Get()) {
			return ResultStatus::notSupported;
		}
		if (parameters.sampleRateHz == 0) {
			return ResultStatus::invalidParameter;
		}

		// ES0340 2.12.1 and ES022 2.11.1: a master in PCM long synchronisation with 16-bit data extended to 32 bits makes WS every
		// 16 bits. Only the non-extended format is allowed for a master in that standard.
		if (parameters.mode == Mode::Master && parameters.standard == Standard::PCMLong
			&& parameters.dataFormat == DataFormat::B16Extended) {
			return ResultStatus::notSupported;
		}

		// ES0340 2.11.1: a slave SPI3 in Philips or PCM mode can lose or shift the first samples when WS arrives early. The
		// timing depends on the master, so the adapter accepts the standard and does not refuse it. MSB or LSB justified
		// avoids the erratum. The connectivity sheet (ES022) has no such item (see I2SAdapterF1.md).
		return ResultStatus::ok;
	}


	// Finds the I2SDIV/ODD pair that gives the requested rate. The divider is 2*I2SDIV+ODD and I2SDIV must be 2..255, so the
	// divider is 4..511. The arithmetic follows the ST HAL: the bit clock frame is 2 channels for the I2S standards and 1 channel
	// for PCM, and with MCK the MCK is 8 (16-bit channels) or 4 (32-bit channels) times that bit clock.
	ResultStatus CalculateDivider(uint32& divider) const {
		uint64 channelBits = (parameters.dataFormat == DataFormat::B16) ? 16 : 32;
		uint64 frameBits = channelBits;
		if (parameters.standard != Standard::PCMShort && parameters.standard != Standard::PCMLong) {
			frameBits = channelBits * 2;
		}

		uint64 denominator = frameBits * parameters.sampleRateHz;
		if (parameters.mclkOutput) {
			denominator *= (channelBits == 16) ? 8 : 4;
		}

		// Rounds to the nearest divider, so the rate error stays within half a divider step.
		uint64 rounded = (static_cast<uint64>(inputBusClockHz) * 2 + denominator) / (denominator * 2);
		if (rounded < 4 || rounded > 511) {
			return ResultStatus::invalidParameter;
		}

		divider = static_cast<uint32>(rounded);
		return ResultStatus::ok;
	}


	// Words per frame on the wire: two channels, one DR access per channel for 16-bit data and two for 24/32-bit data.
	uint32 FrameWords() const {
		if (parameters.dataFormat == DataFormat::B24 || parameters.dataFormat == DataFormat::B32) {
			return 4;
		}
		return 2;
	}


	uint32 CastMode() const {
		if (parameters.mode == Mode::Master) {
			return (parameters.direction == Direction::Tx) ? LL_I2S_MODE_MASTER_TX : LL_I2S_MODE_MASTER_RX;
		}
		return (parameters.direction == Direction::Tx) ? LL_I2S_MODE_SLAVE_TX : LL_I2S_MODE_SLAVE_RX;
	}


	uint32 CastStandard() const {
		switch (parameters.standard) {
			case Standard::Philips: return LL_I2S_STANDARD_PHILIPS;
			case Standard::MSB: return LL_I2S_STANDARD_MSB;
			case Standard::LSB: return LL_I2S_STANDARD_LSB;
			case Standard::PCMShort: return LL_I2S_STANDARD_PCM_SHORT;
			case Standard::PCMLong: return LL_I2S_STANDARD_PCM_LONG;
			case Standard::PDM: break;
		}
		SystemAbort();
		return 0;
	}


	uint32 CastDataFormat() const {
		switch (parameters.dataFormat) {
			case DataFormat::B16: return LL_I2S_DATAFORMAT_16B;
			case DataFormat::B16Extended: return LL_I2S_DATAFORMAT_16B_EXTENDED;
			case DataFormat::B24: return LL_I2S_DATAFORMAT_24B;
			case DataFormat::B32: return LL_I2S_DATAFORMAT_32B;
		}
		SystemAbort();
		return 0;
	}


	uint32 CastClockPolarity() const {
		switch (parameters.clockPolarity) {
			case ClockPolarity::High: return LL_I2S_POLARITY_HIGH;
			case ClockPolarity::Low: return LL_I2S_POLARITY_LOW;
		}
		SystemAbort();
		return 0;
	}
};
