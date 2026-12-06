#pragma once
#include <Adapter/DMAAdapter.h>


// STM32F1 DMA port: DMA1 with channels 1..7 and DMA2 with channels 1..5 (RM0008 section 13; DMA2 exists on the high-density
// and connectivity parts only). The F1 has channels, not streams, and no request selector: the request of each peripheral is
// wired to one channel (RM0008 section 13.3.7, Table 78 for DMA1 and Table 79 for DMA2).
//
// Request selection: DMAPeripheralOption is a request code, built from the controller, the channel the request is wired to,
// and a number. Initialization() refuses a non-memory-to-memory transfer whose request is not wired to this channel, so
// the caller cannot start a USART1 transmit on DMA1 channel 3. The data adapters check the same codes with CheckPeripheral().
//
// Modes:
//  - Direct mode only: no FIFO and no bursts (RM0008 13.3.4 alignment rules are not used). A peripheral width that differs from
//    the memory width is refused with invalidParameter.
//  - Memory-to-memory runs on any channel (MEM2MEM bit, RM0008 13.3.3) and starts when EN is set. It may not be circular, so that
//    pair is refused with notSupported. The peripheral side is the source, as in the other ports.
//  - CNDTR counts items of the common width, so a transfer size is divided by the item width and is at most 65535 items.
//  - The half-transfer interrupt is enabled for a run only when onHalfTransfer is set at StartTransfer time.
//  - Channel configuration is written only while EN is clear. If EN is still set, Initialization() and StartTransfer() return
//    busy and leave the channel alone; Stop() is the only call that aborts a run.
//  - Flags are cleared with the specific CTCIF, CHTIF and CTEIF bits. The CGIF bit is not written while a run is active, because
//    ES096 section 2.4.1 says that clearing the global flag of an active channel can make its automatic disable fail and omit
//    the TEIF flag. Deinitialization() writes it, after it has disabled the channel.
//  - GetStatus() reports ok when a circular channel is enabled, because circular mode never completes. It reports stop when a
//    normal-mode channel was stopped before it completed.
//
// BSP must:
//  - Enable the DMA clock (RCC_AHBENR DMA1EN or DMA2EN) before the adapter is used. The adapter does not configure the RCC tree;
//    Initialization() returns notReady while the clock is off.
//  - Enable the NVIC line of each channel the adapter uses and call IrqHandler() of the adapter that owns the channel from it:
//    DMA1_Channel1_IRQn..DMA1_Channel7_IRQn and DMA2_Channel1_IRQn..DMA2_Channel3_IRQn. On the parts where DMA2 channels 4 and 5 share
//    one vector (DMA2_Channel4_5_IRQn), that vector calls IrqHandler() of both adapters. The connectivity line has DMA2_Channel4_IRQn
//    and DMA2_Channel5_IRQn separately.
//  - Error flags (TEIF) are delivered on the same vector and reported through onError.


using ADMA = class DMAAdapterF1;


// Packs a request code: the controller (1 for DMA1, 2 for DMA2) in bits 16..23, the channel in bits 8..15 and the number of the
// request in bits 0..7. The number only keeps the codes of the requests apart.
inline constexpr uint32 DmaF1RequestCode(uint32 controller, uint32 channel, uint32 number) {
	return (controller << 16) | (channel << 8) | number;
}


class DMAAdapterF1: public DMAAdapter<DMA_TypeDef> {
public:
	// The requests of the peripherals, from RM0008 Table 78 (DMA1) and Table 79 (DMA2). The request of a timer channel or update
	// event is the timer's own DMA request, which the timer port enables in the timer.
	struct Peripheral {
		// DMA1 (Table 78).
		static inline constexpr DMAPeripheralOption Adc1     { DmaF1RequestCode(1, 1, 1) };
		static inline constexpr DMAPeripheralOption Spi1Rx   { DmaF1RequestCode(1, 2, 2) };
		static inline constexpr DMAPeripheralOption Spi1Tx   { DmaF1RequestCode(1, 3, 3) };
		static inline constexpr DMAPeripheralOption Spi2Rx   { DmaF1RequestCode(1, 4, 4) };
		static inline constexpr DMAPeripheralOption Spi2Tx   { DmaF1RequestCode(1, 5, 5) };
		static inline constexpr DMAPeripheralOption Usart3Tx { DmaF1RequestCode(1, 2, 6) };
		static inline constexpr DMAPeripheralOption Usart3Rx { DmaF1RequestCode(1, 3, 7) };
		static inline constexpr DMAPeripheralOption Usart1Tx { DmaF1RequestCode(1, 4, 8) };
		static inline constexpr DMAPeripheralOption Usart1Rx { DmaF1RequestCode(1, 5, 9) };
		static inline constexpr DMAPeripheralOption Usart2Rx { DmaF1RequestCode(1, 6, 10) };
		static inline constexpr DMAPeripheralOption Usart2Tx { DmaF1RequestCode(1, 7, 11) };
		static inline constexpr DMAPeripheralOption I2c2Tx   { DmaF1RequestCode(1, 4, 12) };
		static inline constexpr DMAPeripheralOption I2c2Rx   { DmaF1RequestCode(1, 5, 13) };
		static inline constexpr DMAPeripheralOption I2c1Tx   { DmaF1RequestCode(1, 6, 14) };
		static inline constexpr DMAPeripheralOption I2c1Rx   { DmaF1RequestCode(1, 7, 15) };
		static inline constexpr DMAPeripheralOption Tim1Ch1  { DmaF1RequestCode(1, 2, 16) };
		static inline constexpr DMAPeripheralOption Tim1Ch4  { DmaF1RequestCode(1, 4, 17) };
		static inline constexpr DMAPeripheralOption Tim1Trig { DmaF1RequestCode(1, 4, 18) };
		static inline constexpr DMAPeripheralOption Tim1Com  { DmaF1RequestCode(1, 4, 19) };
		static inline constexpr DMAPeripheralOption Tim1Up   { DmaF1RequestCode(1, 5, 20) };
		static inline constexpr DMAPeripheralOption Tim1Ch3  { DmaF1RequestCode(1, 6, 21) };
		static inline constexpr DMAPeripheralOption Tim2Ch3  { DmaF1RequestCode(1, 1, 22) };
		static inline constexpr DMAPeripheralOption Tim2Up   { DmaF1RequestCode(1, 2, 23) };
		static inline constexpr DMAPeripheralOption Tim2Ch1  { DmaF1RequestCode(1, 5, 24) };
		static inline constexpr DMAPeripheralOption Tim2Ch2  { DmaF1RequestCode(1, 7, 25) };
		static inline constexpr DMAPeripheralOption Tim2Ch4  { DmaF1RequestCode(1, 7, 26) };
		static inline constexpr DMAPeripheralOption Tim3Ch3  { DmaF1RequestCode(1, 2, 27) };
		static inline constexpr DMAPeripheralOption Tim3Ch4  { DmaF1RequestCode(1, 3, 28) };
		static inline constexpr DMAPeripheralOption Tim3Up   { DmaF1RequestCode(1, 3, 29) };
		static inline constexpr DMAPeripheralOption Tim3Ch1  { DmaF1RequestCode(1, 6, 30) };
		static inline constexpr DMAPeripheralOption Tim3Trig { DmaF1RequestCode(1, 6, 31) };
		static inline constexpr DMAPeripheralOption Tim4Ch1  { DmaF1RequestCode(1, 1, 32) };
		static inline constexpr DMAPeripheralOption Tim4Ch2  { DmaF1RequestCode(1, 4, 33) };
		static inline constexpr DMAPeripheralOption Tim4Ch3  { DmaF1RequestCode(1, 5, 34) };
		static inline constexpr DMAPeripheralOption Tim4Up   { DmaF1RequestCode(1, 7, 35) };

		// DMA2 (Table 79). Several requests share a channel of DMA2; only one of them may be enabled at a time (RM0008 13.3.7).
		static inline constexpr DMAPeripheralOption Spi3Rx   { DmaF1RequestCode(2, 1, 36) };
		static inline constexpr DMAPeripheralOption Spi3Tx   { DmaF1RequestCode(2, 2, 37) };
		static inline constexpr DMAPeripheralOption Tim5Ch4  { DmaF1RequestCode(2, 1, 38) };
		static inline constexpr DMAPeripheralOption Tim5Trig { DmaF1RequestCode(2, 1, 39) };
		static inline constexpr DMAPeripheralOption Tim5Ch3  { DmaF1RequestCode(2, 2, 40) };
		static inline constexpr DMAPeripheralOption Tim5Up   { DmaF1RequestCode(2, 2, 41) };
		static inline constexpr DMAPeripheralOption Tim5Ch2  { DmaF1RequestCode(2, 4, 42) };
		static inline constexpr DMAPeripheralOption Tim5Ch1  { DmaF1RequestCode(2, 5, 43) };
		static inline constexpr DMAPeripheralOption Tim6Up   { DmaF1RequestCode(2, 3, 44) };
		static inline constexpr DMAPeripheralOption Tim7Up   { DmaF1RequestCode(2, 4, 45) };
		static inline constexpr DMAPeripheralOption Tim8Ch3  { DmaF1RequestCode(2, 1, 46) };
		static inline constexpr DMAPeripheralOption Tim8Up   { DmaF1RequestCode(2, 1, 47) };
		static inline constexpr DMAPeripheralOption Tim8Ch4  { DmaF1RequestCode(2, 2, 48) };
		static inline constexpr DMAPeripheralOption Tim8Trig { DmaF1RequestCode(2, 2, 49) };
		static inline constexpr DMAPeripheralOption Tim8Com  { DmaF1RequestCode(2, 2, 50) };
		static inline constexpr DMAPeripheralOption Tim8Ch1  { DmaF1RequestCode(2, 3, 51) };
		static inline constexpr DMAPeripheralOption Tim8Ch2  { DmaF1RequestCode(2, 5, 52) };
		static inline constexpr DMAPeripheralOption Uart4Rx   { DmaF1RequestCode(2, 3, 53) };
		static inline constexpr DMAPeripheralOption Uart4Tx   { DmaF1RequestCode(2, 5, 54) };
		static inline constexpr DMAPeripheralOption Sdio      { DmaF1RequestCode(2, 4, 55) };
		static inline constexpr DMAPeripheralOption Adc3      { DmaF1RequestCode(2, 5, 56) };

		// The DAC requests of Table 79: DAC_Channel1 on channel 3 and DAC_Channel2 on channel 4, both shared with TIM6_UP and TIM7_UP.
		static inline constexpr DMAPeripheralOption DacChannel1 { DmaF1RequestCode(2, 3, 57) };
		static inline constexpr DMAPeripheralOption DacChannel2 { DmaF1RequestCode(2, 4, 58) };
	};


private:
	// Bit offset of each flag inside its group of four bits in ISR and IFCR (RM0008 sections 13.4.1 and 13.4.2). Each channel
	// has its own group: GIF at 4 * (channel - 1), then TCIF, HTIF and TEIF. The GIF bit is written only by Deinitialization(), after the channel is off (ES096 2.4.1).
	enum class ChannelFlag : uint8 {
		TransferComplete = 1,
		HalfTransfer = 2,
		TransferError = 3
	};

	// Latched by IrqHandler so GetStatus still reports the outcome after the ISR has cleared the flags.
	bool transferComplete = false;
	bool transferError = false;

	// Set by StartTransfer, cleared by Stop(), completion and error. IrqHandler uses it to drop the events of a channel that
	// was stopped while it drains: the interrupts stay enabled until the channel is off.
	bool running = false;


public:
	DMAAdapterF1(): DMAAdapter(nullptr, 1) { }
	DMAAdapterF1(DMA_TypeDef *dma, uint32 channel): DMAAdapter(dma, channel) { }


	~DMAAdapterF1() {
		if (peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}


	// Turns this channel off. The channel is disabled with its interrupts first, as Stop() does, and then LL_DMA_DeInit resets
	// this channel alone: its CCR, CNDTR, CPAR and CMAR, and its flags, through the CGIF bit of the channel. The F1 LL source has no
	// all-channels path, so the controller and the other channels are not reset. The channel is already disabled when CGIF is
	// written, so the clear does not reach an active channel (ES096 section 2.4.1 is about active channels only).
	virtual ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		if (!IsChannelValid()) {
			return ResultStatus::invalidParameter;
		}

		LL_DMA_DisableChannel(dmaHandle, dmaChannel);
		LL_DMA_DisableIT_TC(dmaHandle, dmaChannel);
		LL_DMA_DisableIT_HT(dmaHandle, dmaChannel);
		LL_DMA_DisableIT_TE(dmaHandle, dmaChannel);

		// LL_DMA_DeInit returns 0 for SUCCESS and 1 for ERROR. A channel that passed IsChannelValid() is never an error.
		if (LL_DMA_DeInit(dmaHandle, dmaChannel) != 0U) {
			return ResultStatus::error;
		}

		running = false;
		transferComplete = false;
		transferError = false;
		lastTransferSize = 0;
		runCircular = false;

		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}


	virtual ResultStatus Initialization() override {
		if (!IsChannelValid()) {
			return ResultStatus::invalidParameter;
		}

		if (parameters.priority > 3) {
			return ResultStatus::invalidParameter;
		}

		ResultStatus status = BeforeInitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		// The clock belongs to the BSP; the adapter only verifies it is on.
		if (!IsClockEnabled()) {
			return ResultStatus::notReady;
		}

		// Memory-to-memory has no request, so it is not checked against the route. It may not be circular.
		if (parameters.direction == Direction::MemoryToMemory) {
			if (parameters.circularMode) {
				return ResultStatus::notSupported;
			}
		} else if (!ServesRequest()) {
			return ResultStatus::invalidParameter;
		}

		if (CheckWidths() != ResultStatus::ok) {
			return ResultStatus::invalidParameter;
		}

		// The channel configuration is write-protected while EN is set. Return busy and leave the channel alone: disabling a
		// running channel would abort it without a TC or TE flag. The caller retries after Stop().
		if (LL_DMA_IsEnabledChannel(dmaHandle, dmaChannel) != 0) {
			return ResultStatus::busy;
		}

		LL_DMA_SetDataTransferDirection(dmaHandle, dmaChannel, CastDirection());
		LL_DMA_SetChannelPriorityLevel(dmaHandle, dmaChannel, CastPriority());
		LL_DMA_SetMode(dmaHandle, dmaChannel, parameters.circularMode ? LL_DMA_MODE_CIRCULAR : LL_DMA_MODE_NORMAL);
		LL_DMA_SetPeriphIncMode(dmaHandle, dmaChannel, CastPeriphIncMode());
		LL_DMA_SetMemoryIncMode(dmaHandle, dmaChannel, CastMemoryIncMode());
		LL_DMA_SetPeriphSize(dmaHandle, dmaChannel, CastDataWidth());
		LL_DMA_SetMemorySize(dmaHandle, dmaChannel, CastMemoryDataWidth());

		return AfterInitialization();
	}


	virtual ResultStatus StartTransfer(const uint8* from, uint8* to, uint32 size) override {
		// Initialization() checks the clock and the channel state and writes every pending setter value, so a value stored
		// while a run was active is applied before this transfer.
		ResultStatus status = Initialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		uint32 count = 0;
		status = ItemCount(size, ItemBytes(), 0xFFFFu, count);
		if (status != ResultStatus::ok) {
			return status;
		}

		// Stale flags from the previous run would fire as soon as the channel is enabled.
		ClearChannelFlags();

		if (parameters.direction == Direction::MemoryToPeripheral) {
			LL_DMA_SetMemoryAddress(dmaHandle, dmaChannel, AddressValue(from));
			LL_DMA_SetPeriphAddress(dmaHandle, dmaChannel, AddressValue(to));
		} else {
			LL_DMA_SetPeriphAddress(dmaHandle, dmaChannel, AddressValue(from));
			LL_DMA_SetMemoryAddress(dmaHandle, dmaChannel, AddressValue(to));
		}

		LL_DMA_SetDataLength(dmaHandle, dmaChannel, count);

		// The transfer error interrupt is always on: it stops the channel in hardware.
		LL_DMA_EnableIT_TE(dmaHandle, dmaChannel);

		if (parameters.enableTransferCompleteIT) {
			LL_DMA_EnableIT_TC(dmaHandle, dmaChannel);
		} else {
			LL_DMA_DisableIT_TC(dmaHandle, dmaChannel);
		}

		if (onHalfTransfer) {
			LL_DMA_EnableIT_HT(dmaHandle, dmaChannel);
		} else {
			LL_DMA_DisableIT_HT(dmaHandle, dmaChannel);
		}

		transferComplete = false;
		transferError = false;
		lastTransferSize = count;

		running = true;
		LatchRunMode();
		LL_DMA_EnableChannel(dmaHandle, dmaChannel);
		return ResultStatus::ok;
	}


	// The only call that aborts a run. The channel is off when this returns; the interrupts of the run are suppressed by the
	// running latch in IrqHandler().
	virtual ResultStatus Stop() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (!IsChannelValid()) {
			return ResultStatus::invalidParameter;
		}

		running = false;
		LL_DMA_DisableChannel(dmaHandle, dmaChannel);
		return ResultStatus::ok;
	}


	virtual ResultStatus GetStatus() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (!IsChannelValid()) {
			return ResultStatus::invalidParameter;
		}

		if (transferError || IsFlagActive(ChannelFlag::TransferError)) {
			return ResultStatus::error;
		}

		// Circular mode never completes, so the completion latch says nothing about the run.
		// ok means the channel is still cycling; stop means it has been stopped.
		if (IsCircular()) {
			if (IsChannelEnabled()) {
				return ResultStatus::ok;
			}
			return ResultStatus::stop;
		}

		if (transferComplete || IsFlagActive(ChannelFlag::TransferComplete)) {
			return ResultStatus::ok;
		}

		// Stopped before completion: the run is over and will not complete.
		if (!IsChannelEnabled()) {
			return ResultStatus::stop;
		}

		return ResultStatus::busy;
	}


	virtual inline void IrqHandler() override {
		if (!IsChannelValid()) {
			return;
		}

		// A stopped channel still raises its enabled interrupts while it drains. Clear the flags and report nothing.
		if (!running) {
			ClearChannelFlags();
			return;
		}

		// A transfer error ends the run: the channel is disabled here as well, so the callers see the same state on every part.
		if (IsFlagActive(ChannelFlag::TransferError) && LL_DMA_IsEnabledIT_TE(dmaHandle, dmaChannel) != 0) {
			LL_DMA_DisableChannel(dmaHandle, dmaChannel);
			LL_DMA_DisableIT_TE(dmaHandle, dmaChannel);
			LL_DMA_DisableIT_TC(dmaHandle, dmaChannel);
			LL_DMA_DisableIT_HT(dmaHandle, dmaChannel);

			ClearChannelFlags();
			running = false;
			transferError = true;
			CallError();
			return;
		}

		if (IsFlagActive(ChannelFlag::HalfTransfer) && LL_DMA_IsEnabledIT_HT(dmaHandle, dmaChannel) != 0) {
			// Normal mode raises half-transfer once; circular mode keeps it for every half.
			if (!IsCircular()) {
				LL_DMA_DisableIT_HT(dmaHandle, dmaChannel);
			}

			ClearFlag(ChannelFlag::HalfTransfer);
			CallHalfTransfer();
		}

		if (IsFlagActive(ChannelFlag::TransferComplete) && LL_DMA_IsEnabledIT_TC(dmaHandle, dmaChannel) != 0) {
			// In normal mode the channel has stopped, so the run ends here and the other interrupts of this run are switched off.
			if (!IsCircular()) {
				running = false;
				LL_DMA_DisableIT_TC(dmaHandle, dmaChannel);
				LL_DMA_DisableIT_HT(dmaHandle, dmaChannel);
				LL_DMA_DisableIT_TE(dmaHandle, dmaChannel);
			}

			ClearFlag(ChannelFlag::TransferComplete);
			transferComplete = true;
			CallTransferComplete();
		}
	}


	// True when this adapter is the given channel of the given controller. A port uses it to check that a request is on the
	// channel the chip wires it to.
	bool IsChannel(DMA_TypeDef *controller, uint32 channel) const {
		return dmaHandle == controller && dmaChannel == channel;
	}


private:
	bool IsChannelValid() const {
		return dmaHandle != nullptr && dmaChannel >= 1 && dmaChannel <= MaxChannel();
	}


	// DMA2 has five channels; DMA1 has seven.
	uint32 MaxChannel() const {
		return IsDma2() ? 5 : 7;
	}


	// DMA2 exists only on the high-density and connectivity parts. The CMSIS macro is absent on the others.
	bool IsDma2() const {
		#if defined(DMA2)
			return dmaHandle == DMA2;
		#else
			return false;
		#endif
	}


	bool IsClockEnabled() const {
		// The DMA2 clock bit is absent from the headers of the parts without DMA2, so the branch is compiled only where it exists.
		#if defined(LL_AHB1_GRP1_PERIPH_DMA2)
			if (IsDma2()) {
				return LL_AHB1_GRP1_IsEnabledClock(LL_AHB1_GRP1_PERIPH_DMA2) != 0;
			}
		#endif

		return LL_AHB1_GRP1_IsEnabledClock(LL_AHB1_GRP1_PERIPH_DMA1) != 0;
	}


	// The controller number in the request code: 1 for DMA1, 2 for DMA2.
	uint32 ControllerNumber() const {
		return IsDma2() ? 2 : 1;
	}


	// True when the request code names this controller and channel.
	bool ServesRequest() const {
		uint32 request = parameters.peripheral.Get();
		return ((request >> 16) & 0xFFu) == ControllerNumber() && ((request >> 8) & 0xFFu) == dmaChannel;
	}


	bool IsChannelEnabled() const {
		return LL_DMA_IsEnabledChannel(dmaHandle, dmaChannel) != 0;
	}


	// Masks the CIRC bit only; the port never sets any other mode bit.
	bool IsCircular() const {
		return (LL_DMA_GetMode(dmaHandle, dmaChannel) & LL_DMA_MODE_CIRCULAR) != 0;
	}


	uint32 FlagMask(ChannelFlag flag) const {
		return static_cast<uint32>(1) << (4U * (dmaChannel - 1U) + static_cast<uint32>(flag));
	}


	bool IsFlagActive(ChannelFlag flag) const {
		return (dmaHandle->ISR & FlagMask(flag)) != 0;
	}


	void ClearFlag(ChannelFlag flag) {
		dmaHandle->IFCR = FlagMask(flag);
	}


	// Clears the TC, HT and TE flags of this channel by their own bits. The GIF bit is not written here (ES096 section 2.4.1).
	void ClearChannelFlags() {
		dmaHandle->IFCR = FlagMask(ChannelFlag::TransferComplete) | FlagMask(ChannelFlag::HalfTransfer) | FlagMask(ChannelFlag::TransferError);
	}


	// The register takes a 32-bit address. The cast goes through uintptr_t, so a 64-bit host build of the port compiles.
	static uint32 AddressValue(const void *address) {
		return static_cast<uint32>(reinterpret_cast<uintptr_t>(address));
	}


	uint32 ItemBytes() const {
		return static_cast<uint32>(parameters.dataWidth) / 8;
	}


	// The peripheral is the source for peripheral-to-memory and memory-to-memory, and the destination for memory-to-peripheral.
	// Each side is derived from the requested address mode and that role, so the mode is applied to the side it names.
	bool PeripheralIsSource() const {
		return parameters.direction != Direction::MemoryToPeripheral;
	}


	bool SourceIncrements() const {
		return parameters.addressMode == AddressMode::IncrementingToFixed
			|| parameters.addressMode == AddressMode::IncrementingToIncrementing;
	}


	bool DestinationIncrements() const {
		return parameters.addressMode == AddressMode::FixedToIncrementing
			|| parameters.addressMode == AddressMode::IncrementingToIncrementing;
	}


	uint32 CastDirection() const {
		switch (parameters.direction) {
			case Direction::MemoryToPeripheral: return LL_DMA_DIRECTION_MEMORY_TO_PERIPH;
			case Direction::PeripheralToMemory: return LL_DMA_DIRECTION_PERIPH_TO_MEMORY;
			case Direction::MemoryToMemory:     return LL_DMA_DIRECTION_MEMORY_TO_MEMORY;
		}
		SystemAbort();
		return 0;
	}


	// Priority is range-checked in Initialization(), so the switch only sees 0..3.
	uint32 CastPriority() const {
		switch (parameters.priority) {
			case 0: return LL_DMA_PRIORITY_LOW;
			case 1: return LL_DMA_PRIORITY_MEDIUM;
			case 2: return LL_DMA_PRIORITY_HIGH;
			case 3: return LL_DMA_PRIORITY_VERYHIGH;
		}
		SystemAbort();
		return 0;
	}


	// PSIZE takes the peripheral alignment code. The width is the same on both sides: CheckWidths() has already refused a pair that differs.
	uint32 CastDataWidth() const {
		switch (parameters.dataWidth) {
			case DataWidth::B8:  return LL_DMA_PDATAALIGN_BYTE;
			case DataWidth::B16: return LL_DMA_PDATAALIGN_HALFWORD;
			case DataWidth::B32: return LL_DMA_PDATAALIGN_WORD;
		}
		SystemAbort();
		return 0;
	}


	// MSIZE takes the memory alignment code, which is a different field value from PSIZE's (RM0008 13.4.3, MSIZE at bit 10).
	uint32 CastMemoryDataWidth() const {
		switch (parameters.dataWidth) {
			case DataWidth::B8:  return LL_DMA_MDATAALIGN_BYTE;
			case DataWidth::B16: return LL_DMA_MDATAALIGN_HALFWORD;
			case DataWidth::B32: return LL_DMA_MDATAALIGN_WORD;
		}
		SystemAbort();
		return 0;
	}


	uint32 CastPeriphIncMode() const {
		bool increments = PeripheralIsSource() ? SourceIncrements() : DestinationIncrements();
		return increments ? LL_DMA_PERIPH_INCREMENT : LL_DMA_PERIPH_NOINCREMENT;
	}


	uint32 CastMemoryIncMode() const {
		bool increments = PeripheralIsSource() ? DestinationIncrements() : SourceIncrements();
		return increments ? LL_DMA_MEMORY_INCREMENT : LL_DMA_MEMORY_NOINCREMENT;
	}
};
