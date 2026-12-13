#pragma once
#include <Adapter/Port/Nordic/Platform.h>
#include <Adapter/UartAdapter.h>
#include <Utilities/Time/Ticks.h>
#include <cstddef>
#include <cstdint>
#include <iterator>


using AUart = class UartAdapterNRF52;


// UART on the nRF52840 UARTE peripheral, with EasyDMA and interrupt-driven asynchronous transfers. The instance is a parameter: UARTE0
// (NRF_UARTE0) or UARTE1 (NRF_UARTE1). UARTE0 shares its register block with the legacy UART0 of the chip, so only one of the two is used.
//
// The pins are pin numbers (port * 32 + pin). SetParameters configures the transmit pin as an output and the receive pin as an input.
// When both are the same pin, the pin is an output with its input buffer connected: the transmitter drives it and the receiver reads it,
// the single-wire loopback of the self-test. Both signals belong to one peripheral, so no two peripherals drive the pin. The hardware
// flow-control pins (RTS and CTS) are used only with FlowControl::RtsCts. The pins a mode does not use keep the configuration they had.
//
// The baud rate is one of the values of the BAUDRATE register (UARTE_BAUDRATE_BAUDRATE_*, MDK nrf52840_bitfields.h lines 17364 to 17381).
// Any other rate is refused with invalidParameter. The BAUDRATE accuracy depends on the HFCLK source (MDK nrf52840_bitfields.h line 17359).
//
// EasyDMA reads its transmit buffer, and writes its receive buffer, only in RAM (0x20000000 to 0x3FFFFFFF; nrf_common.h
// nrf_dma_accessible_check, lines 322 to 341, is the nrfx check of the same range). A buffer outside RAM is copied through a bounce
// buffer for a blocking transfer, which is split into pieces of at most bounceBytes. An asynchronous transfer needs a buffer in RAM and
// returns invalidParameter otherwise. A piece is at most 0xFFFF bytes, the 16-bit MAXCNT (nrf52840_bitfields.h lines 17394 to 17416).
//
// The frame: the CONFIG register holds the parity (even only: PARITY Included, MDK line 17438; odd is not in the register), the stop bits
// (STOP One or Two, bit 4) and the hardware flow control (HWFC). The data length is eight bits, which the register does not select.
// The oversampling is not a field of the register: B16 is accepted and B8 returns notSupported. Errors are the ERRORSRC bits (overrun,
// parity, framing and break, MDK lines 17254 to 17281), read after each piece and cleared by writing them back. The break condition is
// reported as Error::Frame, the contract having no break error. The noise error is not reported by the hardware.
//
// Blocking transfers poll the end events, up to the timeout of SetTimeout, for each piece. A receive that times out is stopped with
// TASKS_STOPRX, and the wait for the receiver timeout event (RXTO) is the nrfx sequence of nrfx_uarte.c (wait_for_rx_completion and the
// abort at lines 1508 to 1522 and 1573 to 1575). An asynchronous transfer completes in the interrupt: the owner's UARTE interrupt calls
// IrqHandler(). The NVIC line is the board's, and it is shared with the other peripherals of the instance (nrf52840.h IRQn table, line 87,
// UART0_UARTE0_IRQn). The adapter enables only the interrupt bits of its asynchronous transfers.
//
// Not supported: the continuous asynchronous modes (the base returns notSupported), data lengths other than eight bits, two-bit
// oversampling, odd parity, and hardware flow control with only one of RTS and CTS.
//
//   UartAdapterNRF52 uart(NRF_UARTE0, { .txd = 6, .rxd = 8 });
class UartAdapterNRF52 : public UartAdapter<NRF_UARTE_Type> {
public:
	// Marks a pin that is not connected.
	static constexpr uint32 noPin = 0xFFFFFFFFU;


	// The pins as pin numbers (port * 32 + pin). A pin left at noPin is refused when the mode or the flow control needs it.
	struct Pins {
		uint32 txd = noPin;
		uint32 rxd = noPin;
		uint32 rts = noPin;
		uint32 cts = noPin;
	};


	// The pin numbers from this value up are not pins of the nRF52840 (P0 has 32 pins and P1 has 16).
	static constexpr uint32 pinCount = 48U;

	// The size of the bounce buffer of a blocking transfer, and the largest piece that is copied through it.
	static constexpr uint32 bounceBytes = 256U;

	// The largest count of one EasyDMA transfer: MAXCNT is 16 bits.
	static constexpr uint32 easyDmaMaxBytes = 0xFFFFU;


private:
	struct BaudOption {
		uint32 baudRate;
		uint32 registerValue;
	};


	// The baud rates of the BAUDRATE register, with the register value of each (MDK nrf52840_bitfields.h lines 17364 to 17381).
	static constexpr BaudOption baudOptions[] = {
		{ 1200U, UARTE_BAUDRATE_BAUDRATE_Baud1200 },
		{ 2400U, UARTE_BAUDRATE_BAUDRATE_Baud2400 },
		{ 4800U, UARTE_BAUDRATE_BAUDRATE_Baud4800 },
		{ 9600U, UARTE_BAUDRATE_BAUDRATE_Baud9600 },
		{ 14400U, UARTE_BAUDRATE_BAUDRATE_Baud14400 },
		{ 19200U, UARTE_BAUDRATE_BAUDRATE_Baud19200 },
		{ 28800U, UARTE_BAUDRATE_BAUDRATE_Baud28800 },
		{ 31250U, UARTE_BAUDRATE_BAUDRATE_Baud31250 },
		{ 38400U, UARTE_BAUDRATE_BAUDRATE_Baud38400 },
		{ 56000U, UARTE_BAUDRATE_BAUDRATE_Baud56000 },
		{ 57600U, UARTE_BAUDRATE_BAUDRATE_Baud57600 },
		{ 76800U, UARTE_BAUDRATE_BAUDRATE_Baud76800 },
		{ 115200U, UARTE_BAUDRATE_BAUDRATE_Baud115200 },
		{ 230400U, UARTE_BAUDRATE_BAUDRATE_Baud230400 },
		{ 250000U, UARTE_BAUDRATE_BAUDRATE_Baud250000 },
		{ 460800U, UARTE_BAUDRATE_BAUDRATE_Baud460800 },
		{ 921600U, UARTE_BAUDRATE_BAUDRATE_Baud921600 },
		{ 1000000U, UARTE_BAUDRATE_BAUDRATE_Baud1M }
	};

	// The RAM of the nRF52840 that EasyDMA reads and writes.
	static constexpr uint32 ramFirstAddress = 0x20000000U;
	static constexpr uint32 ramLastAddress = 0x3FFFFFFFU;

	// The pin numbers per port, and the wait of a stop: an abort gives the transfer this long to report that it stopped.
	static constexpr uint32 pinsPerPort = 32U;
	static constexpr uint32 stopTimeoutMs = 10U;

	// The error bits of ERRORSRC, all four, and the interrupt bits of the asynchronous transfers.
	static constexpr uint32 errorSourceMask = UARTE_ERRORSRC_OVERRUN_Msk | UARTE_ERRORSRC_PARITY_Msk |
		UARTE_ERRORSRC_FRAMING_Msk | UARTE_ERRORSRC_BREAK_Msk;
	static constexpr uint32 transmitInterruptMask = UARTE_INTENSET_ENDTX_Msk | UARTE_INTENSET_TXSTOPPED_Msk;
	// The error bit belongs to the receive: its errors are the receiver's, and the bit is cleared with the receive's end.
	static constexpr uint32 receiveInterruptMask = UARTE_INTENSET_ENDRX_Msk | UARTE_INTENSET_RXTO_Msk | UARTE_INTENSET_ERROR_Msk;
	static constexpr uint32 allInterruptMask = transmitInterruptMask | receiveInterruptMask;

	// A PSEL register with CONNECT set: the pin is not connected to the peripheral signal (MDK nrf52840_bitfields.h line 17311).
	static constexpr uint32 pselDisconnected = UARTE_PSEL_TXD_CONNECT_Disconnected << UARTE_PSEL_TXD_CONNECT_Pos;

	Pins pins{};
	alignas(4) uint8 transmitBounce[bounceBytes]{};
	alignas(4) uint8 receiveSink[bounceBytes]{};


public:
	UartAdapterNRF52() : UartAdapter(nullptr) {
	}


	UartAdapterNRF52(NRF_UARTE_Type *uarte, Pins pinSelection) : UartAdapter(uarte), pins(pinSelection) {
	}


	~UartAdapterNRF52() {
		if(peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}


	// The register value of a baud rate of the BAUDRATE register. Returns false for a rate the register does not offer.
	static bool BaudRegisterFor(uint32 baudRate, uint32 &registerValue) {
		for (std::size_t index = 0; index < std::size(baudOptions); index++) {
			if(baudOptions[index].baudRate == baudRate) {
				registerValue = baudOptions[index].registerValue;
				return true;
			}
		}

		return false;
	}


	virtual void AbortReceive() override {
		if(uartHandle != nullptr) {
			uartHandle->TASKS_STOPRX = UARTE_TASKS_STOPRX_TASKS_STOPRX_Trigger;
		}
	}


	virtual void AbortTransmit() override {
		if(uartHandle != nullptr) {
			uartHandle->TASKS_STOPTX = UARTE_TASKS_STOPTX_TASKS_STOPTX_Trigger;
		}
	}


	// The interrupt of the instance. It completes the asynchronous transfers, and reports their errors through onError. The owner's
	// interrupt handler for the UARTE calls it.
	virtual void IrqHandler() override {
		if(uartHandle == nullptr) {
			return;
		}

		if(uartHandle->EVENTS_ERROR != 0) {
			uartHandle->EVENTS_ERROR = 0;
			ReportErrors();
		}

		// An event is cleared only by the transfer that owns it: a blocking transfer polls its own event, and an interrupt of another
		// transfer must not clear it.
		if(txState == ResultStatus::busy && (uartHandle->EVENTS_ENDTX != 0 || uartHandle->EVENTS_TXSTOPPED != 0)) {
			uartHandle->EVENTS_ENDTX = 0;
			uartHandle->EVENTS_TXSTOPPED = 0;
			uartHandle->INTENCLR = transmitInterruptMask;
			txDataCounter = uartHandle->TXD.AMOUNT;
			txState = ResultStatus::ready;
			CallInterrupt(Irq::Tx);
		}

		if(rxState == ResultStatus::busy && (uartHandle->EVENTS_ENDRX != 0 || uartHandle->EVENTS_RXTO != 0)) {
			uartHandle->EVENTS_ENDRX = 0;
			uartHandle->EVENTS_RXTO = 0;
			uartHandle->INTENCLR = receiveInterruptMask;
			rxDataCounter = uartHandle->RXD.AMOUNT;
			rxState = ResultStatus::ready;
			CallInterrupt(Irq::Rx);
		}
	}


	// Turns the UARTE off. The pins stay as they are configured, and the NVIC line is left to the board. A transfer in progress is stopped
	// and its asynchronous state is set back to ready.
	virtual ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		uartHandle->INTENCLR = allInterruptMask;
		uartHandle->TASKS_STOPTX = UARTE_TASKS_STOPTX_TASKS_STOPTX_Trigger;
		uartHandle->TASKS_STOPRX = UARTE_TASKS_STOPRX_TASKS_STOPRX_Trigger;
		uartHandle->ENABLE = UARTE_ENABLE_ENABLE_Disabled;

		txState = ResultStatus::ready;
		rxState = ResultStatus::ready;
		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}


protected:
	virtual ResultStatus Initialization() override {
		ResultStatus status = BeforeInitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		status = CheckParameters();
		if(status != ResultStatus::ok) {
			return status;
		}

		uint32 baudRegister = 0;
		BaudRegisterFor(parameters.baudRate, baudRegister);

		const bool transmit = parameters.mode != Mode::Rx;
		const bool receive = parameters.mode != Mode::Tx;
		const bool flowControl = parameters.flowControl != FlowControl::None;

		// The pin selects, the baud rate and the frame change only while the peripheral is disabled. A transfer in progress is stopped
		// and its asynchronous state is set back to ready, as Deinitialization does; otherwise a read armed before new parameters would
		// stay busy, with its interrupt off.
		uartHandle->INTENCLR = allInterruptMask;
		uartHandle->TASKS_STOPTX = UARTE_TASKS_STOPTX_TASKS_STOPTX_Trigger;
		uartHandle->TASKS_STOPRX = UARTE_TASKS_STOPRX_TASKS_STOPRX_Trigger;
		uartHandle->ENABLE = UARTE_ENABLE_ENABLE_Disabled;
		txState = ResultStatus::ready;
		rxState = ResultStatus::ready;

		if(transmit) {
			ConfigurePin(pins.txd, true, receive && pins.rxd == pins.txd);
		}

		if(receive) {
			ConfigurePin(pins.rxd, false, false);
		}

		if(flowControl) {
			ConfigurePin(pins.rts, true, false);
			ConfigurePin(pins.cts, false, false);
		}

		uartHandle->PSEL.TXD = transmit ? PinSelect(pins.txd) : pselDisconnected;
		uartHandle->PSEL.RXD = receive ? PinSelect(pins.rxd) : pselDisconnected;
		uartHandle->PSEL.RTS = flowControl ? PinSelect(pins.rts) : pselDisconnected;
		uartHandle->PSEL.CTS = flowControl ? PinSelect(pins.cts) : pselDisconnected;
		uartHandle->BAUDRATE = baudRegister;
		uartHandle->CONFIG = ConfigField();
		uartHandle->ENABLE = UARTE_ENABLE_ENABLE_Enabled;

		return AfterInitialization();
	}


	virtual ResultStatus WriteByteArray(uint8 *buffer, uint32 size) override {
		if(peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		if(parameters.mode == Mode::Rx) {
			return ResultStatus::notSupported;
		}

		if(txState == ResultStatus::busy) {
			return ResultStatus::busy;
		}

		uint32 done = 0;
		while (done < size) {
			const uint8 *part = buffer + done;
			const uint32 remaining = size - done;
			const bool inRam = IsInRam(AddressOf(part), remaining);
			const uint32 count = inRam ? Smaller(remaining, easyDmaMaxBytes) : Smaller(remaining, bounceBytes);

			const uint8 *source = part;
			if(!inRam) {
				CopyBytes(transmitBounce, part, count);
				source = transmitBounce;
			}

			ResultStatus status = TransmitPiece(source, count);
			if(status != ResultStatus::ok) {
				return status;
			}

			done += count;
		}

		return ResultStatus::ok;
	}


	virtual ResultStatus ReadByteArray(uint8 *buffer, uint32 size) override {
		if(peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		if(parameters.mode == Mode::Tx) {
			return ResultStatus::notSupported;
		}

		if(rxState == ResultStatus::busy) {
			return ResultStatus::busy;
		}

		uint32 done = 0;
		while (done < size) {
			uint8 *part = buffer + done;
			const uint32 remaining = size - done;
			const bool inRam = IsInRam(AddressOf(part), remaining);
			const uint32 count = inRam ? Smaller(remaining, easyDmaMaxBytes) : Smaller(remaining, bounceBytes);

			uint8 *target = inRam ? part : receiveSink;
			ResultStatus status = ReceivePiece(target, count);
			if(status != ResultStatus::ok) {
				return status;
			}

			if(!inRam) {
				CopyBytes(part, receiveSink, count);
			}

			done += count;
		}

		return ResultStatus::ok;
	}


	virtual ResultStatus WriteByteArrayAsync(uint8 *buffer, uint32 size) override {
		if(peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		if(parameters.mode == Mode::Rx) {
			return ResultStatus::notSupported;
		}

		if(txState == ResultStatus::busy) {
			return ResultStatus::busy;
		}

		if(size > easyDmaMaxBytes || !IsInRam(AddressOf(buffer), size)) {
			return ResultStatus::invalidParameter;
		}

		txState = ResultStatus::busy;
		txDataPointer = buffer;
		txDataNeed = size;
		txDataCounter = 0;

		uartHandle->INTENCLR = transmitInterruptMask;
		uartHandle->EVENTS_ENDTX = 0;
		uartHandle->EVENTS_TXSTOPPED = 0;
		uartHandle->TXD.PTR = AddressOf(buffer);
		uartHandle->TXD.MAXCNT = size;
		uartHandle->INTENSET = transmitInterruptMask;
		uartHandle->TASKS_STARTTX = UARTE_TASKS_STARTTX_TASKS_STARTTX_Trigger;

		return ResultStatus::ok;
	}


	virtual ResultStatus ReadByteArrayAsync(uint8 *buffer, uint32 size) override {
		if(peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		if(parameters.mode == Mode::Tx) {
			return ResultStatus::notSupported;
		}

		if(rxState == ResultStatus::busy) {
			return ResultStatus::busy;
		}

		if(size > easyDmaMaxBytes || !IsInRam(AddressOf(buffer), size)) {
			return ResultStatus::invalidParameter;
		}

		rxState = ResultStatus::busy;
		rxDataPointer = buffer;
		rxDataNeed = size;
		rxDataCounter = 0;

		uartHandle->INTENCLR = receiveInterruptMask;
		uartHandle->EVENTS_ENDRX = 0;
		uartHandle->EVENTS_RXTO = 0;
		uartHandle->ERRORSRC = errorSourceMask;
		uartHandle->RXD.PTR = AddressOf(buffer);
		uartHandle->RXD.MAXCNT = size;
		uartHandle->INTENSET = receiveInterruptMask;
		uartHandle->TASKS_STARTRX = UARTE_TASKS_STARTRX_TASKS_STARTRX_Trigger;

		return ResultStatus::ok;
	}


private:
	static uint32 AddressOf(const void *pointer) {
		return static_cast<uint32>(reinterpret_cast<std::uintptr_t>(pointer));
	}


	static uint32 Smaller(uint32 first, uint32 second) {
		return first < second ? first : second;
	}


	static bool IsPin(uint32 pinNumber) {
		return pinNumber < pinCount;
	}


	// True when the length bytes from address all lie in RAM. The end is computed in 64 bits, so an address near the top of the space is
	// not wrapped to a low one.
	static bool IsInRam(uint32 address, uint32 length) {
		const uint64 lastAddress = static_cast<uint64>(address) + length - 1;
		return address >= ramFirstAddress && lastAddress <= ramLastAddress;
	}


	// The PSEL register of a connected pin: the pin in bits 4 to 0 and the port in bit 5 (UARTE_PSEL_TXD_PORT_Pos in
	// nrf52840_bitfields.h). All four PSEL registers have this layout.
	static uint32 PinSelect(uint32 pinNumber) {
		return (pinNumber % pinsPerPort) | ((pinNumber / pinsPerPort) << UARTE_PSEL_TXD_PORT_Pos);
	}


	// Checks the parameters before any register is written, so a refused call leaves the peripheral as it was. The refusals are the
	// options the hardware does not have.
	ResultStatus CheckParameters() const {
		if(parameters.dataBits == DataBits::B7) {
			return ResultStatus::notSupported;
		}

		if(parameters.parity == Parity::Odd) {
			return ResultStatus::notSupported;
		}

		if(parameters.overSampling == OverSampling::B8) {
			return ResultStatus::notSupported;
		}

		if(parameters.flowControl == FlowControl::Rts || parameters.flowControl == FlowControl::Cts) {
			return ResultStatus::notSupported;
		}

		uint32 baudRegister = 0;
		if(!BaudRegisterFor(parameters.baudRate, baudRegister)) {
			return ResultStatus::invalidParameter;
		}

		if(parameters.mode != Mode::Rx && !IsPin(pins.txd)) {
			return ResultStatus::invalidParameter;
		}

		if(parameters.mode != Mode::Tx && !IsPin(pins.rxd)) {
			return ResultStatus::invalidParameter;
		}

		if(parameters.flowControl == FlowControl::RtsCts && (!IsPin(pins.rts) || !IsPin(pins.cts))) {
			return ResultStatus::invalidParameter;
		}

		return ResultStatus::ok;
	}


	// The CONFIG register: HWFC, the parity (PARITY Included is the even parity bit) and the stop bits (STOP Two is bit 4). The MDK
	// register layout is nrf52840_bitfields.h lines 17425 to 17444.
	uint32 ConfigField() const {
		uint32 value = 0;

		if(parameters.flowControl == FlowControl::RtsCts) {
			value |= UARTE_CONFIG_HWFC_Enabled << UARTE_CONFIG_HWFC_Pos;
		}

		if(parameters.parity == Parity::Even) {
			value |= UARTE_CONFIG_PARITY_Included << UARTE_CONFIG_PARITY_Pos;
		}

		if(parameters.stopBits == StopBits::B2) {
			value |= UARTE_CONFIG_STOP_Two << UARTE_CONFIG_STOP_Pos;
		}

		return value;
	}


	// A pin as an output (the transmitter or RTS), or as an input (the receiver or CTS). The output keeps its input buffer when the pin
	// is also the receive pin, so the receiver reads it. A noPin is left alone.
	static void ConfigurePin(uint32 pinNumber, bool output, bool inputConnected) {
		if(!IsPin(pinNumber)) {
			return;
		}

		NRF_GPIO_Type *port = pinNumber < pinsPerPort ? NRF_P0 : NRF_P1;
		const uint32 index = pinNumber % pinsPerPort;
		const uint32 mask = 1U << index;

		if(output) {
			const uint32 input = inputConnected ? GPIO_PIN_CNF_INPUT_Connect : GPIO_PIN_CNF_INPUT_Disconnect;
			port->PIN_CNF[index] = (GPIO_PIN_CNF_DIR_Output << GPIO_PIN_CNF_DIR_Pos) | (input << GPIO_PIN_CNF_INPUT_Pos);
			port->DIRSET = mask;
		} else {
			port->PIN_CNF[index] = (GPIO_PIN_CNF_DIR_Input << GPIO_PIN_CNF_DIR_Pos) |
				(GPIO_PIN_CNF_INPUT_Connect << GPIO_PIN_CNF_INPUT_Pos);
			port->DIRCLR = mask;
		}
	}


	static void CopyBytes(uint8 *destination, const uint8 *source, uint32 count) {
		for (uint32 index = 0; index < count; index++) {
			destination[index] = source[index];
		}
	}


	// Reports the error bits of ERRORSRC through onError, in the order overrun, parity, framing and break, and clears them. The break
	// condition is a framing error. Returns true when a bit was set.
	bool ReportErrors() {
		const uint32 sources = uartHandle->ERRORSRC & errorSourceMask;
		uartHandle->ERRORSRC = errorSourceMask;

		if((sources & UARTE_ERRORSRC_OVERRUN_Msk) != 0) {
			CallError(Error::Overrun);
		}

		if((sources & UARTE_ERRORSRC_PARITY_Msk) != 0) {
			CallError(Error::Parity);
		}

		if((sources & UARTE_ERRORSRC_FRAMING_Msk) != 0) {
			CallError(Error::Frame);
		}

		if((sources & UARTE_ERRORSRC_BREAK_Msk) != 0) {
			CallError(Error::Frame);
		}

		return sources != 0;
	}


	// One EasyDMA transmit of count bytes, at most 0xFFFF, from a buffer in RAM. Waits for ENDTX, up to the timeout. On a timeout the
	// transmitter is stopped, and the wait for TXSTOPPED is short.
	ResultStatus TransmitPiece(const uint8 *source, uint32 count) {
		uartHandle->EVENTS_ENDTX = 0;
		uartHandle->EVENTS_TXSTOPPED = 0;
		uartHandle->TXD.PTR = AddressOf(source);
		uartHandle->TXD.MAXCNT = count;
		uartHandle->TASKS_STARTTX = UARTE_TASKS_STARTTX_TASKS_STARTTX_Trigger;

		const uint32 startTick = System::GetTick32();
		while (uartHandle->EVENTS_ENDTX == 0) {
			if(Ticks::Exceeded(System::GetTick32(), startTick, timeout)) {
				uartHandle->TASKS_STOPTX = UARTE_TASKS_STOPTX_TASKS_STOPTX_Trigger;

				const uint32 stopTick = System::GetTick32();
				while (uartHandle->EVENTS_TXSTOPPED == 0 && !Ticks::Exceeded(System::GetTick32(), stopTick, stopTimeoutMs)) {
				}

				uartHandle->EVENTS_ENDTX = 0;
				uartHandle->EVENTS_TXSTOPPED = 0;
				return ResultStatus::timeout;
			}
		}

		uartHandle->EVENTS_ENDTX = 0;
		return ResultStatus::ok;
	}


	// One EasyDMA receive of count bytes, at most 0xFFFF, into a buffer in RAM. Waits for ENDRX, up to the timeout. On a timeout the
	// receiver is stopped and the bytes received so far are left in the buffer; the call returns timeout. The error bits are read after
	// the piece, and the first call with an error bit set returns error.
	ResultStatus ReceivePiece(uint8 *target, uint32 count) {
		uartHandle->EVENTS_ENDRX = 0;
		uartHandle->EVENTS_RXTO = 0;
		uartHandle->ERRORSRC = errorSourceMask;
		uartHandle->RXD.PTR = AddressOf(target);
		uartHandle->RXD.MAXCNT = count;
		uartHandle->TASKS_STARTRX = UARTE_TASKS_STARTRX_TASKS_STARTRX_Trigger;

		const uint32 startTick = System::GetTick32();
		while (uartHandle->EVENTS_ENDRX == 0) {
			if(Ticks::Exceeded(System::GetTick32(), startTick, timeout)) {
				uartHandle->TASKS_STOPRX = UARTE_TASKS_STOPRX_TASKS_STOPRX_Trigger;

				const uint32 stopTick = System::GetTick32();
				while (uartHandle->EVENTS_RXTO == 0 && !Ticks::Exceeded(System::GetTick32(), stopTick, stopTimeoutMs)) {
				}

				uartHandle->EVENTS_ENDRX = 0;
				uartHandle->EVENTS_RXTO = 0;
				return ResultStatus::timeout;
			}
		}

		uartHandle->EVENTS_ENDRX = 0;
		uartHandle->EVENTS_RXTO = 0;
		if(ReportErrors()) {
			return ResultStatus::error;
		}

		return ResultStatus::ok;
	}
};
