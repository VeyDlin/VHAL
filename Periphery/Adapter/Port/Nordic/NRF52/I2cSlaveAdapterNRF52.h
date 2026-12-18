#pragma once
#include <Adapter/Port/Nordic/Platform.h>
#include <Adapter/I2cAdapter.h>
#include <Adapter/Port/Nordic/NRF52/Helper/TwisSlaveSequence.h>
#include <System/System.h>
#include <cstddef>
#include <cstdint>
#include <span>


// I2C slave on the nRF52840 TWIS peripheral, with EasyDMA. The instance is a parameter: TWIS0 (NRF_TWIS0) or TWIS1 (NRF_TWIS1). TWIS0 shares
// its register block with TWIM0, SPIM0 and SPIS0, and TWIS1 with TWIM1, SPIM1 and SPIS1 (MDK nrf52840.h, base addresses at lines 3003 and
// 3009, and the IRQ table at lines 88 and 89). An instance runs one of these peripherals at a time, so a TWIS slave and an I2cAdapterNRF52
// master cannot share an instance. The interrupt line of an instance is shared with its neighbours, so the board's handler calls the
// handlers of this adapter (IrqEventHandler and IrqErrorHandler) for its line.
//
// The pins are pin numbers (port * 32 + pin). The pins are configured as the master's are (I2cAdapterNRF52.h): an input with the input
// buffer connected, the pull-up on, and the drive S0D1, the open-drain drive of the bus (MDK nrf52840_bitfields.h line 8429).
//
// The TWIS has no clock: the master sets the rate, so the speed of the parameters is not used. The TWIS always stretches SCL (clock
// stretching is always on), and 10-bit addressing, the 16/9 duty cycle and the input filters are not supported (notSupported). The
// address is seven bits: ADDRESS[0] holds it, and CONFIG enables ADDRESS0 only.
//
// The transfer is driven by the events of the TWIS, through TwisSlaveSequence (Helper/TwisSlaveSequence.h), which holds the callback
// order and the hold. The events are WRITE and READ (the address matched, and the direction), STOPPED (the end of the transfer) and ERROR.
// The adapter arms the transfer with the tasks the sequence returns:
//   - A WRITE is served by PREPARERX (TASKS_PREPARERX, nRF52840 PS, the TWIS chapter), after RXD is set to the receive buffer.
//   - A READ is served by PREPARETX (TASKS_PREPARETX) after TXD is set to the transmit buffer and filled through onSlaveWrite.
//   - The received bytes are delivered at STOPPED, with RXD.AMOUNT as the count, and Stop and EndTransfer follow.
// The TWIS stretches SCL until one of the two PREPARE tasks is triggered, so a hold (HoldSlave inside onSlaveAddressMatch) is only the
// missing PREPARE: nothing is armed until ReleaseSlave replays the match. The hold does not use SUSPEND or RESUME, which the TWIS has for
// the shortcuts READ_SUSPEND and WRITE_SUSPEND, and the adapter sets no shortcut.
//
// The overflow: a byte past RXD.MAXCNT is NACKed and dropped, with EVENTS_ERROR and ERRORSRC.OVERFLOW (MDK nrf52840_bitfields.h, lines
// 16356 and 16357: "RX buffer overflow detected, and prevented"), and it is reported as OverUnderRun. A read past TXD.MAXCNT sends the ORC
// byte (set to 0xFF here) with ERRORSRC.OVERREAD (MDK line 16344: "TX buffer over-read detected, and prevented"), which is the normal end
// of a long read and is not reported. A NACK after a data byte (ERRORSRC.DNACK, MDK line 16350) is cleared with the other flags, and it
// is not reported as an error of its own; the overflow that causes it is reported.
//
// The buffers must be in RAM, because EasyDMA reads and writes them, and a buffer is at most 0xFFFF bytes (the 16-bit MAXCNT,
// nrf52840_bitfields.h lines 16422 and 16452). The TWIS has no bounce buffer here, so SetSlaveBuffers refuses a buffer outside RAM.
//
// Buffer lifetime: EasyDMA reads and writes the two spans while a transfer runs, at any time after the listen starts. The caller keeps
// them alive, and does not touch them, from StartSlaveListen until StopSlaveListen or Deinitialization. SetSlaveBuffers while the listen
// is on returns busy and keeps the old spans.
//
// The interrupt of the instance: the board's handler calls IrqErrorHandler first and then IrqEventHandler. An overflow then reaches onError
// before the STOPPED that ends its transfer. The NVIC line is enabled by the board (as for the TWIM).
//
// Stopping the listen (StopSlaveListen) clears ENABLE: a disabled TWIS releases the bus, which the nrfx TWIS driver relies on when it
// uninitializes (nrfx_twis.c lines 88 to 93, and 627 with nrf_twis.h line 810, which writes ENABLE Disabled). A hold ends with the listen.
// A hold ends with an error too: the adapter triggers TASKS_STOP (MDK nrf52840_bitfields.h line 16108, "Stop TWI transaction"), and the
// STOPPED event then closes the transfer.
//
//   I2cSlaveAdapterNRF52 slave(NRF_TWIS1, I2cSlaveAdapterNRF52::Pins{ .scl = 17, .sda = 20 });
class I2cSlaveAdapterNRF52 : public I2cAdapter<NRF_TWIS_Type> {
public:
	// Marks a pin that is not connected.
	static constexpr uint32 noPin = 0xFFFFFFFFU;


	// Returns the current task, for the owner of a replay (SetCurrentTaskHook).
	using CurrentTaskFunction = const void *(*)();


	// The pins as pin numbers (port * 32 + pin).
	struct Pins {
		uint32 scl = noPin;
		uint32 sda = noPin;
	};


	// The pin numbers from this value up are not pins of the nRF52840 (P0 has 32 pins and P1 has 16).
	static constexpr uint32 pinCount = 48U;


	// The callbacks of the sequence: each call goes to the user callback of the base (I2cAdapter.h), in the order the sequence gives.
	struct CallbackSink {
		I2cSlaveAdapterNRF52& adapter;

		void AddressMatch(bool isRead) {
			adapter.CallSlaveAddressMatch(isRead);
		}

		void Read(uint8 data) {
			adapter.CallSlaveRead(data);
		}

		uint8 Write() {
			return adapter.CallSlaveWrite();
		}

		void Stop(bool wasRead) {
			adapter.CallSlaveStop(wasRead);
		}

		void EndTransfer() {
			adapter.CallSlaveEndTransfer();
		}

		void OverUnderRun() {
			adapter.CallError(Error::OverUnderRun);
		}
	};


private:
	// The largest 7-bit address (the ADDRESS register holds seven bits, MDK nrf52840_bitfields.h line 16476) and the largest count of one
	// EasyDMA transfer (the 16-bit MAXCNT, line 16423).
	static constexpr uint8 maxDeviceAddress = 0x7FU;
	static constexpr uint32 easyDmaMaxBytes = 0xFFFFU;

	// The over-read character: sent for each byte a master reads past the transmit buffer. The value is the one the TWIS sends when the
	// ORC register is 0xFF (the register is written in Initialization).
	static constexpr uint32 orcValue = 0xFFU;

	// The RAM of the nRF52840 that EasyDMA reads and writes.
	static constexpr uint32 ramFirstAddress = 0x20000000U;
	static constexpr uint32 ramLastAddress = 0x3FFFFFFFU;

	// The pin numbers per port.
	static constexpr uint32 pinsPerPort = 32U;

	// The interrupt bits of the events the adapter serves (MDK nrf52840_bitfields.h lines 16254 to 16293).
	static constexpr uint32 interruptMask = TWIS_INTENSET_WRITE_Msk | TWIS_INTENSET_READ_Msk | TWIS_INTENSET_STOPPED_Msk |
		TWIS_INTENSET_ERROR_Msk;

	// The error bits of ERRORSRC: the overflow, the data NACK and the overread (MDK nrf52840_bitfields.h lines 16344 to 16357).
	static constexpr uint32 errorSourceMask = TWIS_ERRORSRC_OVERFLOW_Msk | TWIS_ERRORSRC_DNACK_Msk | TWIS_ERRORSRC_OVERREAD_Msk;

	Pins pins{};
	TwisSlaveSequence sequence;


public:
	I2cSlaveAdapterNRF52() : I2cAdapter(nullptr, 0) {
	}


	I2cSlaveAdapterNRF52(NRF_TWIS_Type *twis, Pins pinSelection) : I2cAdapter(twis, 0), pins(pinSelection) {
	}


	~I2cSlaveAdapterNRF52() {
		if (peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}


	// The owner of a replay is the task that calls ReleaseSlave. This port has no task scheduler, so by default every call has the same owner
	// (nullptr), and a stop never waits for a replay. A port with a scheduler sets the hook to return its current task handle. A host test
	// does not reach the adapter (it needs the MDK), and tests the owner rule through TwisSlaveSequence instead.
	static void SetCurrentTaskHook(CurrentTaskFunction hook) {
		currentTaskHook = hook;
	}


	// Checks the parameters before any register is written, then keeps them as the current ones. On any status other than ok the previous
	// Parameters are kept, so they match the registers that were left unchanged. Refused with busy while the listen is on, or while a hold
	// or a replay is pending (ruling 36): the caller stops the listen first, so the parameters never change under a transfer.
	virtual ResultStatus SetParameters(Parameters val) override {
		if (sequence.Busy()) {
			return ResultStatus::busy;
		}

		Parameters previous = parameters;
		parameters = val;
		ResultStatus status = Initialization();
		if (status != ResultStatus::ok) {
			parameters = previous;
		}

		if (status == ResultStatus::ok) {
			peripheryState = PeripheryState::initialized;
		}

		return status;
	}


	// Sets the receive and the transmit buffers of the slave. The TWIS writes the received bytes to receive and sends the bytes of transmit,
	// so both must be in RAM and at most 0xFFFF bytes. An empty buffer is allowed here, and StartSlaveListen refuses it. Refused with busy
	// while the listen is on. Busy is checked before the fit, so a busy call reports busy whatever the buffers are.
	ResultStatus SetSlaveBuffers(std::span<uint8> receive, std::span<uint8> transmit) {
		if (sequence.Busy()) {
			return ResultStatus::busy;
		}

		if (!BufferFits(receive) || !BufferFits(transmit)) {
			return ResultStatus::invalidParameter;
		}

		return sequence.SetBuffers(receive, transmit);
	}


	// The hold is the missing PREPARE of the TWIS, so the port can hold the bus after an address match.
	virtual bool SupportsSlaveHold() const override {
		return true;
	}


	// Valid only inside onSlaveAddressMatch. Nothing is prepared after the callback, so SCL stays stretched until ReleaseSlave. Outside the
	// callback it returns busy, and after StopSlaveListen it returns notSupported.
	virtual ResultStatus HoldSlave() override {
		return sequence.RequestHold();
	}


	// Called from a thread. Takes the hold inside a critical section and replays the match: onSlaveAddressMatch runs a second time for
	// the same match, and then the transfer is prepared. Outside a hold it returns ok and does nothing.
	virtual ResultStatus ReleaseSlave() override {
		// The hold state is read and cleared, and the decision to replay is taken, in one critical section. The replay (the callback and
		// the prepare) runs after it, so the section stays short.
		System::CriticalSection(true);
		bool wasRead = false;
		bool replay = sequence.TakeHold(wasRead);
		if (replay) {
			sequence.BeginReplay(CurrentTask());
		}
		System::CriticalSection(false);

		if (!replay) {
			return ResultStatus::ok;
		}

		CallbackSink sink{ *this };
		TwisSlaveSequence::Action action = sequence.Replay(wasRead, sink);

		// A stop from another thread can land after the replay and before the arm. The listen is checked again inside the critical section
		// of the arm, which StopSlaveListen also takes, so a stopped listen triggers no PREPARE. The replay ends in the same section, so a
		// stop that waits for it sees the arm done.
		System::CriticalSection(true);
		Arm(sequence.Admitted(action));
		sequence.EndReplay();
		System::CriticalSection(false);
		return ResultStatus::ok;
	}


	// A slave does not probe other devices, so the master operations are notSupported (CheckDevice, Scan and their asynchronous forms).
	virtual ResultStatus CheckDevice(uint8, uint16) override {
		return ResultStatus::notSupported;
	}


	virtual ResultStatus CheckDeviceAsync(uint8, uint16) override {
		return ResultStatus::notSupported;
	}


	virtual Result<uint8> Scan(uint8 *, uint8) override {
		return ResultStatus::notSupported;
	}


	virtual Result<uint8> ScanAsync(uint8 *, uint8) override {
		return ResultStatus::notSupported;
	}


	// The interrupt of the instance for the transfer events: STOPPED is handled first, so a transfer ends before the next one starts. The
	// board's handler for the line calls IrqErrorHandler before it.
	virtual void IrqEventHandler() override {
		if (i2cHandle == nullptr) {
			return;
		}

		CallbackSink sink{ *this };

		if (i2cHandle->EVENTS_STOPPED != 0) {
			i2cHandle->EVENTS_STOPPED = 0;
			Arm(sequence.OnStoppedEvent(ReceivedCount(), sink));
		}

		if (i2cHandle->EVENTS_READ != 0) {
			i2cHandle->EVENTS_READ = 0;
			Arm(sequence.OnReadEvent(ReceivedCount(), sink));
		}

		if (i2cHandle->EVENTS_WRITE != 0) {
			i2cHandle->EVENTS_WRITE = 0;
			Arm(sequence.OnWriteEvent(ReceivedCount(), sink));
		}
	}


	// The interrupt of the instance for an error. The error source is read and cleared (nrf_twis.h lines 792 to 795,
	// nrf_twis_error_source_get_and_clear: it reads ERRORSRC and writes the value back), and the sequence reports an overflow and ends a hold.
	virtual void IrqErrorHandler() override {
		if (i2cHandle == nullptr) {
			return;
		}

		if (i2cHandle->EVENTS_ERROR != 0) {
			i2cHandle->EVENTS_ERROR = 0;
			const uint32 sources = i2cHandle->ERRORSRC;
			i2cHandle->ERRORSRC = sources & errorSourceMask;

			CallbackSink sink{ *this };
			const bool overflowed = (sources & TWIS_ERRORSRC_OVERFLOW_Msk) != 0;
			Arm(sequence.OnErrorEvent(overflowed, sink));
		}
	}


	// Turns the TWIS off. The listen ends with it, and the pins stay as they are configured. The NVIC line is left to the board.
	virtual ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		StopSlaveListen();

		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}


protected:
	// Sets the pins, the address and the over-read character, with the TWIS disabled. The speed and the rise and fall times are not written:
	// the TWIS has no clock register.
	virtual ResultStatus Initialization() override {
		ResultStatus status = BeforeInitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		status = CheckParameters();
		if (status != ResultStatus::ok) {
			return status;
		}

		i2cHandle->ENABLE = TWIS_ENABLE_ENABLE_Disabled;
		i2cHandle->INTENCLR = interruptMask;

		// The sequence is read by the interrupt, so its reset runs in a critical section, as in StopSlaveListen.
		System::CriticalSection(true);
		sequence.StopListen();
		System::CriticalSection(false);

		ConfigurePin(pins.scl);
		ConfigurePin(pins.sda);

		i2cHandle->PSEL.SCL = PinSelect(pins.scl);
		i2cHandle->PSEL.SDA = PinSelect(pins.sda);
		i2cHandle->ADDRESS[0] = parameters.slaveAddress;
		i2cHandle->CONFIG = TWIS_CONFIG_ADDRESS0_Enabled << TWIS_CONFIG_ADDRESS0_Pos;
		i2cHandle->ORC = orcValue;
		i2cHandle->SHORTS = 0;

		return AfterInitialization();
	}


	// Turns the listen on: the sequence needs both buffers, the events are cleared, and the TWIS is enabled with its interrupts.
	virtual ResultStatus StartSlaveListen() override {
		if (peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		ResultStatus status = sequence.StartListen();
		if (status != ResultStatus::ok) {
			return status;
		}

		i2cHandle->INTENCLR = interruptMask;
		i2cHandle->EVENTS_STOPPED = 0;
		i2cHandle->EVENTS_ERROR = 0;
		i2cHandle->EVENTS_READ = 0;
		i2cHandle->EVENTS_WRITE = 0;
		i2cHandle->ERRORSRC = errorSourceMask;
		i2cHandle->INTENSET = interruptMask;
		i2cHandle->ENABLE = TWIS_ENABLE_ENABLE_Enabled;
		return ResultStatus::ok;
	}


	// Disables the TWIS, which releases the bus (nrf_twis.h line 810 writes ENABLE Disabled), so a hold does not keep SCL low. The disable
	// and the stop of the sequence are one critical section, the one the arm of a replay takes (ReleaseSlave): after this returns, no
	// PREPARE is triggered. A stop from the callback arms nothing either, since the sequence is no longer listening.
	virtual ResultStatus StopSlaveListen() override {
		if (peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		// A replay that another task runs (ReleaseSlave) finishes first, so no callback runs after this returns (ruling 34). The replay of the
		// caller's own task is not waited for: its callback stops the listen, and the replay ends when the callback returns. An interrupt does
		// not wait. The check and the disable are one critical section, so a replay cannot start between them.
		const void *caller = CurrentTask();
		bool waiting = true;
		while (waiting) {
			System::CriticalSection(true);
			waiting = !System::IsInterrupt() && sequence.ReplayOfAnotherTask(caller);
			if (!waiting) {
				i2cHandle->INTENCLR = interruptMask;
				i2cHandle->ENABLE = TWIS_ENABLE_ENABLE_Disabled;
				sequence.StopListen();
			}
			System::CriticalSection(false);

			if (waiting) {
				System::DelayMs(1);
			}
		}
		return ResultStatus::ok;
	}


	// The master side of I2C does not exist on the slave: these are notSupported.
	virtual ResultStatus WriteByteArray(uint8, uint16, uint8, uint8 *, uint32) override {
		return ResultStatus::notSupported;
	}


	virtual ResultStatus ReadByteArray(uint8, uint16, uint8, uint8 *, uint32) override {
		return ResultStatus::notSupported;
	}


	virtual ResultStatus WriteByteArrayAsync(uint8, uint16, uint8, uint8 *, uint32) override {
		return ResultStatus::notSupported;
	}


	virtual ResultStatus ReadByteArrayAsync(uint8, uint16, uint8, uint8 *, uint32) override {
		return ResultStatus::notSupported;
	}


private:
	// The current task, as the hook reports it. Without a hook there is one owner, nullptr.
	static const void *CurrentTask() {
		return currentTaskHook != nullptr ? currentTaskHook() : nullptr;
	}


	static inline CurrentTaskFunction currentTaskHook = nullptr;


	static uint32 AddressOf(const void *pointer) {
		return static_cast<uint32>(reinterpret_cast<std::uintptr_t>(pointer));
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


	// A buffer is refused when it is outside RAM or longer than MAXCNT. An empty buffer is accepted and refused by StartSlaveListen.
	static bool BufferFits(std::span<uint8> buffer) {
		if (buffer.empty()) {
			return true;
		}

		return buffer.size() <= easyDmaMaxBytes && IsInRam(AddressOf(buffer.data()), static_cast<uint32>(buffer.size()));
	}


	// The PSEL register of a connected pin: the pin in bits 4 to 0 and the port in bit 5 (TWIS_PSEL_SCL_PORT_Pos). CONNECT stays 0, which
	// connects the pin.
	static uint32 PinSelect(uint32 pinNumber) {
		return (pinNumber % pinsPerPort) | ((pinNumber / pinsPerPort) << TWIS_PSEL_SCL_PORT_Pos);
	}


	// SCL and SDA: an input with the input buffer connected, the pull-up on and the S0D1 drive, as the master's pins (I2cAdapterNRF52.h).
	static void ConfigurePin(uint32 pinNumber) {
		if (!IsPin(pinNumber)) {
			return;
		}

		NRF_GPIO_Type *port = pinNumber < pinsPerPort ? NRF_P0 : NRF_P1;
		const uint32 index = pinNumber % pinsPerPort;

		port->PIN_CNF[index] = (GPIO_PIN_CNF_DIR_Input << GPIO_PIN_CNF_DIR_Pos) |
			(GPIO_PIN_CNF_INPUT_Connect << GPIO_PIN_CNF_INPUT_Pos) |
			(GPIO_PIN_CNF_PULL_Pullup << GPIO_PIN_CNF_PULL_Pos) |
			(GPIO_PIN_CNF_DRIVE_S0D1 << GPIO_PIN_CNF_DRIVE_Pos);
		port->DIRCLR = 1U << index;
	}


	// Refuses the options the TWIS does not have, and the pins and the address, before any register is written.
	ResultStatus CheckParameters() const {
		if (parameters.mode != Mode::Slave) {
			return ResultStatus::notSupported;
		}

		if (parameters.addressingMode == AddressingMode::B10) {
			return ResultStatus::notSupported;
		}

		if (parameters.dutyCycle == DutyCycle::D16_9) {
			return ResultStatus::notSupported;
		}

		if (parameters.analogFilter || parameters.digitalFilter != 0) {
			return ResultStatus::notSupported;
		}

		if (!parameters.clockStretching) {
			return ResultStatus::notSupported;
		}

		if (parameters.slaveAddress > maxDeviceAddress) {
			return ResultStatus::invalidParameter;
		}

		if (!IsPin(pins.scl) || !IsPin(pins.sda)) {
			return ResultStatus::invalidParameter;
		}

		return ResultStatus::ok;
	}


	// The byte count of the last transfer, from RXD.AMOUNT. The sequence uses it only when a write was open.
	uint32 ReceivedCount() const {
		return i2cHandle->RXD.AMOUNT;
	}


	// Triggers the task the sequence asked for. The receive and the transmit buffers are set in their registers before their PREPARE task.
	void Arm(TwisSlaveSequence::Action action) {
		if (action == TwisSlaveSequence::Action::prepareReceive) {
			std::span<uint8> receive = sequence.ReceiveBuffer();
			i2cHandle->RXD.PTR = AddressOf(receive.data());
			i2cHandle->RXD.MAXCNT = static_cast<uint32>(receive.size());
			i2cHandle->TASKS_PREPARERX = TWIS_TASKS_PREPARERX_TASKS_PREPARERX_Trigger;
		}

		if (action == TwisSlaveSequence::Action::prepareTransmit) {
			std::span<uint8> transmit = sequence.TransmitBuffer();
			i2cHandle->TXD.PTR = AddressOf(transmit.data());
			i2cHandle->TXD.MAXCNT = static_cast<uint32>(transmit.size());
			i2cHandle->TASKS_PREPARETX = TWIS_TASKS_PREPARETX_TASKS_PREPARETX_Trigger;
		}

		if (action == TwisSlaveSequence::Action::stop) {
			i2cHandle->TASKS_STOP = TWIS_TASKS_STOP_TASKS_STOP_Trigger;
		}
	}
};
