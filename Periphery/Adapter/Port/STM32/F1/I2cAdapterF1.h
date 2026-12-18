#pragma once
#include <Adapter/I2cAdapter.h>
#include <Utilities/Data/ByteConverter.h>
#include <Utilities/Time/Ticks.h>


using AI2c = class I2cAdapterF1;


// I2C master on the STM32F1 peripheral (I2C v1, RM0008 chapter 26). Blocking calls poll the flags with the adapter timeout.
// Asynchronous calls run on the event and error interrupts: the event handler walks the transfer through the phases below, one
// bus event at a time.
//
// The BSP must do the following before the first SetParameters():
//   - Enable the bus clock (RCC APB1) and the GPIO alternate function of SCL and SDA, open drain.
//   - Enable NVIC I2Cx_EV_IRQn and I2Cx_ER_IRQn, and call IrqHandler() from both vectors. IrqHandler() picks the error
//     path when an error flag is raised with its interrupt enabled, and the event path otherwise.
//
// Asynchronous transfers with a register address (addressSize 1 or 2) are write-then-read sequences: the register address
// is sent after the device address, and a read continues with a repeated START. The register address is sent high byte
// first. The addressSize of an asynchronous read may be 0, in which case the read starts at once.
//
// The errata constants of the STM32F1 (ES096 Rev 15, medium density):
//   2.8.5  standard mode above 88 kHz can violate Tsu;sta, so standard mode is limited to 88 kHz
//   2.8.4  misplaced STOP: ResetPeripheral() is the workaround
//   2.8.7  analog filter holds a line low: RecoverBus() below
//   2.8.6  NOSTRETCH breaks the slave transmit timing (tVD;DAT): a slave without clock stretching is refused
// The spurious bus error of ES0287 2.9.1 is an F4 errata and is not in ES096, so on the F1 a bus error stays an error.
//
// Slave mode (Parameters::mode Slave), on the 7-bit address Parameters::slaveAddress. It needs clock stretching (ES096 2.8.6):
//   - onSlaveAddressMatch(isRead) on every address match, before any data interrupt is enabled. The direction is SR2 TRA.
//   - onSlaveRead(data) per received byte (RXNE), onSlaveWrite() per byte the master reads (TXE), onSlaveStop(wasRead) and
//     onSlaveEndTransfer() on each STOP. A master NACK after a read ends it (AF) with Stop(true) and EndTransfer, and no error.
//   - HoldSlave() inside onSlaveAddressMatch keeps SCL stretched: ADDR stays set and no event source runs until ReleaseSlave,
//     which runs the match again. An error ends a hold, and StopSlaveListen releases a held address. The BSP's vector calls
//     IrqHandler(), which reads SR2 before SR1 in slave mode.
//
// Not supported: 10-bit addressing, FastPlus (1 MHz), asynchronous CheckDevice and ScanAsync, continuous reception, and a
// slave without clock stretching.


class I2cAdapterF1: public I2cAdapter<I2C_TypeDef> {
private:
	// The highest standard-mode clock (ES096 2.8.5).
	constexpr static uint32 standardModeMaxHz = 88000;

	// The number of reads of a line that is polled after it is driven. The analog filter follows the pin after a transition, so the
	// level is read again for a while before the line is called stuck.
	constexpr static uint32 levelPollLimit = 1000;



	// Where the master is in a transfer. The event interrupt moves it on from one bus event to the next.
	enum class MasterPhase {
		WriteAddress,	// START sent. The device address for write goes out on SB.
		Transmit,		// Device address for write acknowledged. Register address and data bytes go out.
		ReadAddress,	// Repeated START sent. The device address for read goes out on SB.
		Receive			// Device address for read acknowledged. Data bytes come in.
	};


	MasterPhase masterPhase = MasterPhase::WriteAddress;
	bool isReadTransfer = false;
	uint8 registerBytesSent = 0;

	// Slave state. The address match runs in the interrupt, while HoldSlave and ReleaseSlave run from the callback or a thread. The
	// flags that a thread can change are volatile, and each such change runs in a critical section.
	bool slaveTransferIsRead = false;
	// The direction SR2 TRA gave when the interrupt was entered. Only the address match step takes it as the transfer's direction, so a
	// STOP or an acknowledge failure keeps the direction of its own match.
	bool slaveEntryIsRead = false;
	// An acknowledge failure ended a read and its Stop has been reported, so the STOP that follows reports nothing.
	bool slaveReadEnded = false;
	// HoldSlave was called in the address match callback: ADDR stays set and no event source is enabled until ReleaseSlave.
	volatile bool slaveHoldRequested = false;
	// True only while onSlaveAddressMatch runs, the one place where HoldSlave is valid.
	volatile bool slaveInAddressMatch = false;
	// ReleaseSlave set this: the next event runs the address match again for the held ADDR, with the direction of the first match.
	volatile bool slaveAddressReplayPending = false;
	// StopSlaveListen ran inside onSlaveAddressMatch. It has already cleared ADDR and disabled the interrupts, so SlaveAddressMatch
	// must enable nothing when the callback returns. Written by the stop, consumed by the match.
	volatile bool slaveListenStoppedInCallback = false;
	// The listen is armed: StartSlaveListen set it and StopSlaveListen has not cleared it. ResetPeripheral and RecoverBus re-arm the
	// listen after they run when it is set. Written from a thread only.
	bool slaveListening = false;



public:
	I2cAdapterF1() = default;
	I2cAdapterF1(I2C_TypeDef *i2c, uint32 busClockHz):I2cAdapter(i2c, busClockHz) { }


	~I2cAdapterF1() {
		if(peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}



	// Releases a bus whose analog filter holds a line low (ES096 2.8.7). The SCL and SDA pins are driven by hand, open drain, in the
	// order of the errata: SDA is high and then low, and SCL is low, high, and SDA is high again. Each level is read back and a
	// line that does not follow is reported as error; the peripheral then stays disabled and the pins stay as outputs. On success
	// the software reset is pulsed, the pins go back to alternate open drain, and the peripheral is enabled.
	// The PinAdapter type is the GPIO adapter of the SCL and SDA pins: it needs Parameters with mode, pull and speed, Mode with
	// OpenDrain and AlternateOpenDrain, Pull::None and Speed::Medium, SetParameters(), SetState() and GetState().
	template<typename PinAdapter>
	ResultStatus RecoverBus(PinAdapter &scl, PinAdapter &sda) {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		// The lines are driven by hand, which cannot happen inside the address match callback.
		if (state == ResultStatus::busy || slaveInAddressMatch) {
			return ResultStatus::busy;
		}

		// A held slave keeps SCL stretched, and a replay is due. The hold ends here with no replay (SuspendSlaveListenForReset), so the
		// lines are driven only when no one is held. An armed listen is re-armed after the recovery, since the reset clears it.
		bool wasListening = SuspendSlaveListenForReset();
		ResultStatus status = RecoverLines(scl, sda);
		RestoreSlaveListen(wasListening, status);
		return status;
	}



	// Pulses the software reset (CR1 SWRST) and programs the parameters again. The workaround for a misplaced STOP that stops a
	// START from being generated (ES096 2.8.4): the application calls it after the MisplacedStartStop error. It refuses while a
	// master transfer is running, and inside onSlaveAddressMatch. In slave mode no transfer is busy, so a reset cuts a transfer in flight
	// with no callbacks, and an armed listen is re-armed. It is not called from an interrupt.
	ResultStatus ResetPeripheral() {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		// The reset would drop a held address without clearing it, and the callback cannot reset its own transfer, so both refuse.
		if (state == ResultStatus::busy || slaveInAddressMatch) {
			return ResultStatus::busy;
		}

		// A held or replay-pending slave ends with no replay (SuspendSlaveListenForReset). An armed listen is re-armed after the reset,
		// because the reset clears the listen enables, and the application does not have to call SetSlaveListen again.
		bool wasListening = SuspendSlaveListenForReset();
		LL_I2C_EnableReset(i2cHandle);
		LL_I2C_DisableReset(i2cHandle);
		ResultStatus status = Initialization();
		RestoreSlaveListen(wasListening, status);
		return status;
	}



	virtual void IrqEventHandler() override {
		if(parameters.mode ==  Mode::Master) {
			MasterIrqEvent();
		} else {
			SlaveIrqEvent();
		}
	}



	// Ends the transfer that runs, if any, with a STOP, as the error path does, so the bus is not left held. Its interrupts
	// are disabled and its software state is cleared. Then this I2C instance is reset through its own RCC reset bit
	// (LL_I2C_DeInit). The clock, the pins and the NVIC lines are left to the BSP's afterPeripheryDeinitialization. A failed
	// reset returns error and leaves the state and the after-hook alone.
	virtual ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		if (state == ResultStatus::busy) {
			LL_I2C_GenerateStopCondition(i2cHandle);
		}

		// The listen ends first, so a held address is released before the instance is reset.
		StopSlaveListen();
		EndTransfer(ResultStatus::ready);
		masterPhase = MasterPhase::WriteAddress;
		isReadTransfer = false;
		registerBytesSent = 0;
		deviceAddress = 0;
		registerAddress = 0;
		registerAddressSize = 0;
		rxDataNeed = 0;
		rxDataCounter = 0;
		rxDataPointer = nullptr;
		txDataNeed = 0;
		txDataCounter = 0;
		txDataPointer = nullptr;
		slaveTransferIsRead = false;
		slaveReadEnded = false;
		slaveHoldRequested = false;
		slaveInAddressMatch = false;
		slaveAddressReplayPending = false;
		slaveListenStoppedInCallback = false;
		slaveEntryIsRead = false;
		slaveListening = false;

		if(LL_I2C_DeInit(i2cHandle) != static_cast<uint32>(ErrorStatus::SUCCESS)) {
			return ResultStatus::error;
		}

		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}



	virtual void IrqErrorHandler() override {
		if (!LL_I2C_IsEnabledIT_ERR(i2cHandle)) {
			return;
		}

		// The master's error path generates STOP and ends the transfer, which a slave must not do. The slave has its own path.
		if (parameters.mode == Mode::Slave) {
			SlaveErrorHandler();
			return;
		}

		Error found[4] = { Error::None, Error::None, Error::None, Error::None };
		uint8 count = 0;

		if (LL_I2C_IsActiveFlag_BERR(i2cHandle)) {
			LL_I2C_ClearFlag_BERR(i2cHandle);
			found[count++] = Error::MisplacedStartStop;
		}

		if (LL_I2C_IsActiveFlag_ARLO(i2cHandle)) {
			LL_I2C_ClearFlag_ARLO(i2cHandle);
			found[count++] = Error::ArbitrationLost;
		}

		if (LL_I2C_IsActiveFlag_AF(i2cHandle)) {
			LL_I2C_ClearFlag_AF(i2cHandle);
			found[count++] = Error::AcknowledgeFailure;
		}

		if (LL_I2C_IsActiveFlag_OVR(i2cHandle)) {
			LL_I2C_ClearFlag_OVR(i2cHandle);
			found[count++] = Error::OverUnderRun;
		}

		if (count == 0) {
			return;
		}

		// A failed address or data byte, an overrun, or a misplaced START or STOP leaves the bus held until the master sends
		// STOP. Arbitration loss releases the bus by itself, so it does not need STOP.
		bool stopNeeded = false;
		for (uint8 i = 0; i < count; i++) {
			if (found[i] != Error::ArbitrationLost) {
				stopNeeded = true;
			}
		}

		if (stopNeeded && state == ResultStatus::busy) {
			LL_I2C_GenerateStopCondition(i2cHandle);
		}

		EndTransfer(ResultStatus::error);

		for (uint8 i = 0; i < count; i++) {
			CallError(found[i]);
		}
	}



	// Dispatches the vector of an error or an event. Error flags are served only when their interrupt is enabled. Otherwise
	// the flags are left alone, and an event is handled. In slave mode SR2 is read before SR1, as the slave branch of
	// HAL_I2C_EV_IRQHandler does (stm32f1xx_hal_i2c.c): the direction comes from SR2, and an SR2 read after an SR1 read that
	// found ADDR set clears ADDR (LL_I2C_ClearFlag_ADDR, stm32f1xx_ll_i2c.h). A held or released match keeps its direction.
	inline void IrqHandler() {
		if (parameters.mode == Mode::Slave && !slaveHoldRequested && !slaveAddressReplayPending) {
			slaveEntryIsRead = LL_I2C_GetTransferDirection(i2cHandle) == LL_I2C_DIRECTION_WRITE;
		}

		bool errorRaised = LL_I2C_IsActiveFlag_BERR(i2cHandle) || LL_I2C_IsActiveFlag_ARLO(i2cHandle) ||
			LL_I2C_IsActiveFlag_AF(i2cHandle) || LL_I2C_IsActiveFlag_OVR(i2cHandle);

		if (errorRaised && LL_I2C_IsEnabledIT_ERR(i2cHandle)) {
			IrqErrorHandler();
		} else {
			IrqEventHandler();
		}
	}



	// The clock and the pins are set up only while the bus is idle, so a transfer keeps the settings it started with. An armed
	// listen, a held slave and a slave with a pending replay are not idle, so the settings wait until the listen is stopped and
	// the hold is released. A slave without clock stretching and FastPlus are refused before the parameters are stored, so the port
	// keeps the configuration it runs (ES096 2.8.6).
	virtual ResultStatus SetParameters(Parameters val) override {
		if (val.mode == Mode::Slave && !val.clockStretching) {
			return ResultStatus::notSupported;
		}

		// FastPlus is refused before the parameters are stored, so a refused value leaves the port running the parameters it had.
		if (val.speed == Speed::FastPlus) {
			return ResultStatus::notSupported;
		}

		// The flags are read in one critical section, because the interrupt and ReleaseSlave change them. An armed listen counts as busy:
		// its interrupts stay on, so the clock and the pins cannot change under it.
		System::CriticalSection(true);
		bool refused = state == ResultStatus::busy || slaveListening || slaveHoldRequested || slaveAddressReplayPending;
		System::CriticalSection(false);
		if (refused) {
			return ResultStatus::busy;
		}

		parameters = val;
		ResultStatus status = Initialization();
		if(status == ResultStatus::ok) {
			peripheryState = PeripheryState::initialized;
		}

		return status;
	}



	// Answers the own address (ACK) and enables the event and error interrupts. The buffer interrupt is enabled after each address match,
	// once its callback has returned (SlaveAddressMatch). A master transfer in flight keeps the bus, so the listen waits for it.
	// A port that SetParameters has not configured (or that was deinitialized) has no slave setup, so the listen is refused. A master
	// port has no listen either: the slave is configured with Mode::Slave.
	virtual ResultStatus StartSlaveListen() override {
		if (peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		if (parameters.mode != Mode::Slave) {
			return ResultStatus::notSupported;
		}

		if (state == ResultStatus::busy) {
			return ResultStatus::busy;
		}

		RearmSlaveListen();
		slaveListening = true;
		return ResultStatus::ok;
	}


	// Ends the listen. A held address, or one that ReleaseSlave released and no interrupt has served yet, is cleared with the SR1 then
	// SR2 sequence (LL_I2C_ClearFlag_ADDR), so SCL is not left stretched. ST's HAL_I2C_DisableListen_IT (stm32f1xx_hal_i2c.c) only clears
	// ACK and disables the EVT and ERR interrupts, and it leaves a pending ADDR alone. A port that is not listening is not touched at all.
	virtual ResultStatus StopSlaveListen() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		// A port that is not listening is left alone, so a master transfer in flight keeps its registers. A listening port runs no master
		// transfer, since SlaveOwnsPort refuses one.
		if (!slaveListening) {
			return ResultStatus::ok;
		}

		// The flags are read and cleared in a critical section, because the interrupt and ReleaseSlave use them. A stop inside the address
		// match callback counts as held: the match is still open, so its ADDR is cleared here, and SlaveAddressMatch then returns
		// without enabling anything.
		// The interrupt enables go off in the same section as the flags. Otherwise an event could run between the two, and a HoldSlave in
		// that callback would set a hold on a listen that has already stopped.
		System::CriticalSection(true);
		bool inAddressMatch = slaveInAddressMatch;
		bool addressHeld = slaveHoldRequested || slaveAddressReplayPending || inAddressMatch;
		slaveHoldRequested = false;
		slaveInAddressMatch = false;
		slaveAddressReplayPending = false;
		slaveListenStoppedInCallback = inAddressMatch;
		LL_I2C_DisableIT_EVT(i2cHandle);
		LL_I2C_DisableIT_BUF(i2cHandle);
		LL_I2C_DisableIT_ERR(i2cHandle);
		LL_I2C_AcknowledgeNextData(i2cHandle, LL_I2C_NACK);
		slaveListening = false;
		System::CriticalSection(false);

		if (addressHeld) {
			LL_I2C_ClearFlag_ADDR(i2cHandle);
		}

		return ResultStatus::ok;
	}



	// The hold needs clock stretching, and a slave always has it: SetParameters refuses a slave without it (ES096 2.8.6). The
	// check stays, so the answer follows the parameters the port runs.
	virtual bool SupportsSlaveHold() const override {
		return parameters.clockStretching;
	}



	// Valid only inside onSlaveAddressMatch. Outside the callback it returns busy, and without clock stretching notSupported.
	virtual ResultStatus HoldSlave() override {
		if (!slaveInAddressMatch) {
			return ResultStatus::busy;
		}

		if (!SupportsSlaveHold()) {
			return ResultStatus::notSupported;
		}

		slaveHoldRequested = true;
		return ResultStatus::ok;
	}



	// Called from a thread. Ends a hold: the flags are read and changed in one critical section, and ITEVTEN is set there, so the
	// interrupt that it raises (ADDR is still set) runs the address match again. Outside a hold it returns ok and does nothing.
	virtual ResultStatus ReleaseSlave() override {
		System::CriticalSection(true);
		if (slaveHoldRequested) {
			slaveHoldRequested = false;
			slaveAddressReplayPending = true;
			LL_I2C_EnableIT_EVT(i2cHandle);
		}
		System::CriticalSection(false);
		return ResultStatus::ok;
	}



	virtual ResultStatus CheckDevice(uint8 device, uint16 repeat) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (SlaveOwnsPort()) {
			return ResultStatus::busy;
		}

		uint16 repeatCount = 0;
		uint64 tickStart = System::GetMs();

		// Wait for the BUSY flag to clear
		if (isBusyFlag(SET) != ResultStatus::ok) {
			return ResultStatus::busy;
		}

		// Enable the peripheral
		if ((i2cHandle->CR1 & I2C_CR1_PE) != I2C_CR1_PE) {
			i2cHandle->CR1 |= I2C_CR1_PE;
		}

		// Disable POS
		i2cHandle->CR1 &= ~I2C_CR1_POS;

		do {
			// Start
			i2cHandle->CR1 |= I2C_CR1_START;

			tickStart = System::GetMs();
			if (isSB_Flag(RESET) != ResultStatus::ok) {
				return ResultStatus::error;
			}

			// Send the address with the RD bit cleared
			i2cHandle->DR = static_cast<uint8>((device << 1) & ~1U);

			tickStart = System::GetMs();
			bool addressFlag = (i2cHandle->SR1 & I2C_SR1_ADDR) != 0;
			bool acknowledgeFailureFlag = (i2cHandle->SR1 & I2C_SR1_AF) != 0;

			// No flags yet, keep waiting
			while (!addressFlag && !acknowledgeFailureFlag) {
				if (Ticks::Exceeded(System::GetMs(), tickStart, static_cast<uint64>(timeout))) {
					break;
				}
				addressFlag = (i2cHandle->SR1 & I2C_SR1_ADDR) != 0;
				acknowledgeFailureFlag = (i2cHandle->SR1 & I2C_SR1_AF) != 0;
			}

			// The ADDR flag is set: the device acknowledged
			if (i2cHandle->SR1 & I2C_SR1_ADDR) {
				// Send STOP
				i2cHandle->CR1 |= I2C_CR1_STOP;

				// Clear the flags
				(void) i2cHandle->SR1;
				(void) i2cHandle->SR2;

				tickStart = System::GetMs();
				while (i2cHandle->SR2 & I2C_SR2_BUSY) {
					// If BUSY is still set and the time is up, this is an error
					if (Ticks::Exceeded(System::GetMs(), tickStart, static_cast<uint64>(timeout))) {
						return ResultStatus::busy;
					}
				}
				return ResultStatus::ok;
			}

			// No acknowledge: send STOP and clear the AF flag
			i2cHandle->CR1 |= I2C_CR1_STOP;
			i2cHandle->SR1 &= ~I2C_SR1_AF;

			tickStart = System::GetMs();
			while (i2cHandle->SR2 & I2C_SR2_BUSY) {
				// If BUSY is still set and the time is up, this is an error
				if (Ticks::Exceeded(System::GetMs(), tickStart, static_cast<uint64>(timeout))) {
					return ResultStatus::busy;
				}
			}

			repeatCount++;
		} while (repeatCount < repeat);

		return ResultStatus::error;
	}



	virtual ResultStatus CheckDeviceAsync(uint8, uint16) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return ResultStatus::notSupported;
	}



	// Probes the addresses 0x08 to 0x77. The other addresses are reserved by the I2C specification (UM10204). The scan stops
	// when the list is full.
	virtual Result<uint8> Scan(uint8 *listBuffer, uint8 size) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		// Without this, every probe would report busy and the scan would read as an empty bus.
		if (SlaveOwnsPort()) {
			return ResultStatus::busy;
		}

		uint8 count = 0;

		for (uint8 address = 0x08; address <= 0x77 && count < size; address++) {
			if (CheckDevice(address, 1) == ResultStatus::ok) {
				listBuffer[count] = address;
				count++;
			}
		}

		return Ok<uint8>(count);
	}



	virtual Result<uint8> ScanAsync(uint8 *, uint8) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return { ResultStatus::notSupported };
	}



	virtual ResultStatus WriteByteArray(uint8 device, uint16 address, uint8 addressSize, uint8 *writeData, uint32 dataSize) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (SlaveOwnsPort()) {
			return ResultStatus::busy;
		}

		if (addressSize == 0 || addressSize > 2) {
			return ResultStatus::invalidParameter;
		}

		if (isBusyFlag(SET) != ResultStatus::ok) {
			return ResultStatus::busy;
		}

		if ((i2cHandle->CR1 & I2C_CR1_PE) != I2C_CR1_PE) {
			i2cHandle->CR1 |= I2C_CR1_PE;
		}

		i2cHandle->CR1 &= ~I2C_CR1_POS;

		ResultStatus status = RequestMemoryWrite(device, address, addressSize);
		if (status != ResultStatus::ok) {
			return status;
		}

		while (dataSize > 0) {
			if (isTXE_Flag() == ResultStatus::error) {
				i2cHandle->CR1 |= I2C_CR1_STOP;
				return ResultStatus::error;
			}
			i2cHandle->DR = static_cast<uint8>(*writeData);
			writeData++;
			dataSize--;

			if ((isBTF_Flag(SET) != ResultStatus::ok) && (dataSize != 0)) {
				i2cHandle->DR = static_cast<uint8>(*writeData);
				writeData++;
				dataSize--;
			}
		}

		status = isBTF_FlagTimeOut();
		if (status != ResultStatus::ok) {
			if (status == ResultStatus::error) {
				i2cHandle->CR1 |= I2C_CR1_STOP;
			}
			return ResultStatus::error;
		}
		i2cHandle->CR1 |= I2C_CR1_STOP;
		return ResultStatus::ok;
	}



	virtual ResultStatus ReadByteArray(uint8 device, uint16 address, uint8 addressSize, uint8 *readData, uint32 dataSize) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (SlaveOwnsPort()) {
			return ResultStatus::busy;
		}

		uint32 count = dataSize;

		if (addressSize == 0 || addressSize > 2) {
			return ResultStatus::invalidParameter;
		}

		if (isBusyFlag(SET) != ResultStatus::ok) {
			return ResultStatus::busy;
		}

		if ((i2cHandle->CR1 & I2C_CR1_PE) != I2C_CR1_PE) {
			i2cHandle->CR1 |= I2C_CR1_PE;
		}

		i2cHandle->CR1 &= ~I2C_CR1_POS;

		ResultStatus status = RequestMemoryRead(device, address, addressSize);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (dataSize == 0) {
			(void) (i2cHandle->SR1);
			(void) (i2cHandle->SR2);

			i2cHandle->CR1 |= I2C_CR1_STOP;
		} else if (dataSize == 1) {
			i2cHandle->CR1 &= ~I2C_CR1_ACK;

			(void) (i2cHandle->SR1);
			(void) (i2cHandle->SR2);

			i2cHandle->CR1 |= I2C_CR1_STOP;
		} else if (dataSize == 2) {
			i2cHandle->CR1 &= ~I2C_CR1_ACK;

			i2cHandle->CR1 |= I2C_CR1_POS;

			(void) (i2cHandle->SR1);
			(void) (i2cHandle->SR2);
		} else {
			(void) (i2cHandle->SR1);
			(void) (i2cHandle->SR2);
		}


		while (count > 0) {
			if (count <= 3) {

				if (count == 1) {
					if (isRXNE_Flag() != ResultStatus::ok) {
						return ResultStatus::error;
					}
					*readData = static_cast<uint8>(i2cHandle->DR);
					readData++;
					count--;
				} else if (count == 2) {
					if (isBTF_Flag(RESET) != ResultStatus::ok) {
						return ResultStatus::error;
					}
					i2cHandle->CR1 |= I2C_CR1_STOP;
					*readData = static_cast<uint8>(i2cHandle->DR);
					readData++;
					count--;
					*readData = static_cast<uint8>(i2cHandle->DR);
					readData++;
					count--;
				} else { // Three bytes
					if (isBTF_Flag(RESET) != ResultStatus::ok) {
						return ResultStatus::error;
					}
					i2cHandle->CR1 &= ~I2C_CR1_ACK;
					*readData = static_cast<uint8>(i2cHandle->DR);
					readData++;
					count--;
					if (isBTF_Flag(RESET) != ResultStatus::ok) {
						return ResultStatus::error;
					}
					i2cHandle->CR1 |= I2C_CR1_STOP;
					*readData = static_cast<uint8>(i2cHandle->DR);
					readData++;
					count--;
					*readData = static_cast<uint8>(i2cHandle->DR);
					readData++;
					count--;
				}
			} else {
				if (isRXNE_Flag() != ResultStatus::ok) {
					return ResultStatus::error;
				}
				*readData = static_cast<uint8>(i2cHandle->DR);
				readData++;
				count--;
				if (((i2cHandle->SR1 & I2C_SR1_BTF) >> I2C_SR1_BTF_Pos) == SET) {
					*readData = static_cast<uint8>(i2cHandle->DR);
					readData++;
					count--;
				}
			}
		}
		return ResultStatus::ok;
	}



	virtual ResultStatus WriteByteArrayAsync(uint8 device, uint16 address, uint8 addressSize, uint8 *writeData, uint32 dataSize) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (addressSize > 2 || (addressSize == 0 && dataSize == 0)) {
			return ResultStatus::invalidParameter;
		}

		return StartAsync(device, address, addressSize, writeData, dataSize, false);
	}



	virtual ResultStatus ReadByteArrayAsync(uint8 device, uint16 address, uint8 addressSize, uint8 *readData, uint32 dataSize) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (addressSize > 2 || dataSize == 0) {
			return ResultStatus::invalidParameter;
		}

		return StartAsync(device, address, addressSize, readData, dataSize, true);
	}



protected:
	virtual ResultStatus Initialization() override {
		// FastPlus is refused before the user's pre-initialization hook runs, since nothing is set up for it.
		if(parameters.speed == Speed::FastPlus) {
			return ResultStatus::notSupported;
		}

		ResultStatus status = BeforeInitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		// The clock speed is given in hertz. The speed option is in kilohertz.
		LL_I2C_InitTypeDef init = {
			.PeripheralMode = LL_I2C_MODE_I2C,
			.ClockSpeed = ClockSpeedHz(),
			.DutyCycle = parameters.dutyCycle == DutyCycle::D16_9 ? LL_I2C_DUTYCYCLE_16_9 : LL_I2C_DUTYCYCLE_2,
			// LL_I2C_SetOwnAddress1 takes the address in OAR1 bits 7:1 (stm32f1xx_ll_i2c.c, LL_I2C_Init), so the 7-bit address is shifted.
			.OwnAddress1 = static_cast<uint32>(parameters.slaveAddress) << 1U,
			.TypeAcknowledge = LL_I2C_ACK,
			.OwnAddrSize = LL_I2C_OWNADDRESS1_7BIT
		};

		LL_I2C_Init(i2cHandle, &init);

		LL_I2C_SetOwnAddress2(i2cHandle, 0);
		LL_I2C_DisableOwnAddress2(i2cHandle);
		LL_I2C_DisableGeneralCall(i2cHandle);

		if(parameters.clockStretching) {
			LL_I2C_EnableClockStretching(i2cHandle);
		} else {
			LL_I2C_DisableClockStretching(i2cHandle);
		}

		return AfterInitialization();
	}



	// The bus clock in hertz for the configured speed. Standard mode is limited to 88 kHz (ES096 2.8.5).
	virtual uint32 ClockSpeedHz() const {
		uint32 hz = static_cast<uint32>(parameters.speed) * 1000U;
		if (parameters.speed == Speed::Standard && hz > standardModeMaxHz) {
			return standardModeMaxHz;
		}

		return hz;
	}



private:
	// A slave-mode port is not a master. Its listen, its hold and its pending replay own the bus and the interrupts, and the master's
	// interrupt path does not run for them, so a master transfer on it is refused with busy.
	bool SlaveOwnsPort() const {
		return parameters.mode == Mode::Slave;
	}



	// Arms the listen: ACK on, and the event and error interrupts on. The buffer interrupt stays off, since SlaveAddressMatch enables it
	// after each callback. StartSlaveListen, and the reset and the recovery that keep a listen, use this.
	void RearmSlaveListen() {
		LL_I2C_AcknowledgeNextData(i2cHandle, LL_I2C_ACK);
		LL_I2C_EnableIT_EVT(i2cHandle);
		LL_I2C_EnableIT_ERR(i2cHandle);
	}



	// Ends a hold or a pending replay with no replay, as SlaveAbortTransfer does: a held ADDR is cleared with the SR1 then SR2 sequence,
	// so SCL is released, and the match is dropped. Returns whether the listen was armed, so the caller can arm it again afterwards.
	bool SuspendSlaveListenForReset() {
		// The event and error interrupts go off first, in the same section that clears the hold. A match that the interrupt raises after
		// this point then latches no hold, and the reset clears the enables anyway.
		System::CriticalSection(true);
		LL_I2C_DisableIT_EVT(i2cHandle);
		LL_I2C_DisableIT_ERR(i2cHandle);
		bool addressHeld = slaveHoldRequested || slaveAddressReplayPending;
		slaveHoldRequested = false;
		slaveAddressReplayPending = false;
		System::CriticalSection(false);

		if (addressHeld) {
			slaveTransferIsRead = false;
			slaveReadEnded = false;
			LL_I2C_ClearFlag_ADDR(i2cHandle);
		}

		return slaveListening;
	}



	// After a reset or a recovery: a listen that was armed is armed again when the peripheral came up. When it did not come up, the listen
	// is marked off, since its enables were cleared.
	void RestoreSlaveListen(bool wasListening, ResultStatus status) {
		if (!wasListening) {
			return;
		}

		if (status == ResultStatus::ok) {
			RearmSlaveListen();
		} else {
			slaveListening = false;
		}
	}



	// Serves the slave's event interrupt. A hold ignores it, a released match runs again, and otherwise ADDR, then STOPF, then the
	// data interrupts are served in that order.
	inline void SlaveIrqEvent() {
		// A stopped listen runs nothing. StopSlaveListen disables the interrupts in the same critical section that clears the flags, and this
		// guard covers an entry that was already on its way.
		if (!slaveListening) {
			return;
		}

		// A hold enables no event source, so an entry here during a hold is stray: ADDR stays set until ReleaseSlave, and nothing runs.
		if (slaveHoldRequested) {
			return;
		}

		// ReleaseSlave enabled the event interrupt on the held ADDR. The match runs again with the direction the first one read. SR2
		// is not read here, since that read would clear ADDR.
		if (slaveAddressReplayPending) {
			slaveAddressReplayPending = false;
			if (LL_I2C_IsActiveFlag_ADDR(i2cHandle)) {
				SlaveAddressMatch(slaveTransferIsRead);
			}
			return;
		}

		// A fresh match takes the direction the interrupt entry read from SR2 TRA, as ST's I2C_Slave_ADDR does.
		if (LL_I2C_IsActiveFlag_ADDR(i2cHandle)) {
			SlaveAddressMatch(slaveEntryIsRead);
			return;
		}

		if (LL_I2C_IsActiveFlag_STOP(i2cHandle)) {
			SlaveStop();
			return;
		}

		// The transmit side: a byte goes out on TXE, or on BTF when the data and shift registers both hold one (ST's
		// I2C_SlaveTransmit_TXE and I2C_SlaveTransmit_BTF write DR in the same two cases, stm32f1xx_hal_i2c.c).
		if (slaveTransferIsRead) {
			if (LL_I2C_IsActiveFlag_TXE(i2cHandle) || LL_I2C_IsActiveFlag_BTF(i2cHandle)) {
				LL_I2C_TransmitData8(i2cHandle, CallSlaveWrite());
			}
			return;
		}

		// The receive side: a byte is read on RXNE, or on BTF (ST's I2C_SlaveReceive_RXNE and I2C_SlaveReceive_BTF read DR).
		if (LL_I2C_IsActiveFlag_RXNE(i2cHandle) || LL_I2C_IsActiveFlag_BTF(i2cHandle)) {
			CallSlaveRead(LL_I2C_ReceiveData8(i2cHandle));
		}
	}



	// The address match. The callback runs first, with no data interrupt enabled. Then the port decides: a hold leaves ADDR set and
	// enables no event source; otherwise the buffer interrupt is enabled and ADDR is cleared (SR1 then SR2), which lets the transfer go on.
	// A stop inside the callback has already cleared ADDR and disabled the interrupts, so nothing is enabled.
	inline void SlaveAddressMatch(bool isRead) {
		slaveTransferIsRead = isRead;
		slaveReadEnded = false;

		slaveInAddressMatch = true;
		CallSlaveAddressMatch(isRead);
		slaveInAddressMatch = false;

		if (slaveListenStoppedInCallback) {
			slaveListenStoppedInCallback = false;
			return;
		}

		if (slaveHoldRequested) {
			LL_I2C_DisableIT_EVT(i2cHandle);
			LL_I2C_DisableIT_BUF(i2cHandle);
			return;
		}

		LL_I2C_EnableIT_BUF(i2cHandle);
		LL_I2C_ClearFlag_ADDR(i2cHandle);
	}



	// STOPF: the master ended the transfer. The flag is cleared by an SR1 read and a CR1 write (LL_I2C_ClearFlag_STOP,
	// stm32f1xx_ll_i2c.h). A read that an acknowledge failure already ended reports nothing more.
	inline void SlaveStop() {
		LL_I2C_DisableIT_BUF(i2cHandle);
		LL_I2C_ClearFlag_STOP(i2cHandle);

		if (slaveReadEnded) {
			slaveReadEnded = false;
			return;
		}

		CallSlaveStop(slaveTransferIsRead);
		CallSlaveEndTransfer();
	}



	// The master's NACK after its last byte raises AF, which ends a read normally, with no error. Taken from ST's I2C_Slave_AF
	// (stm32f1xx_hal_i2c.c): AF is cleared, and a pending TXE is cleared by a dummy write to DR (I2C_Flush_DR). Then Stop(true) and
	// EndTransfer run. ST's I2C_Slave_AF also disables EVT, BUF and ERR and clears ACK, which ends its listen. This port does not: it
	// disables only BUF, the transfer's data source, and keeps ACK, EVT and ERR on, so the next transaction is served without a re-arm.
	// A receive only clears AF.
	inline void SlaveAcknowledgeFailure() {
		LL_I2C_ClearFlag_AF(i2cHandle);

		if (!slaveTransferIsRead) {
			return;
		}

		LL_I2C_DisableIT_BUF(i2cHandle);
		if (LL_I2C_IsActiveFlag_TXE(i2cHandle)) {
			LL_I2C_TransmitData8(i2cHandle, 0);
		}

		slaveReadEnded = true;
		CallSlaveStop(true);
		CallSlaveEndTransfer();
	}



	// The slave's errors. A bus error, an arbitration loss or an overrun aborts the transfer, and a hold is ended with it. An acknowledge
	// failure is not an error in slave mode (SlaveAcknowledgeFailure).
	inline void SlaveErrorHandler() {
		if (LL_I2C_IsActiveFlag_BERR(i2cHandle)) {
			LL_I2C_ClearFlag_BERR(i2cHandle);
			SlaveAbortTransfer();
			CallError(Error::MisplacedStartStop);
		}

		if (LL_I2C_IsActiveFlag_ARLO(i2cHandle)) {
			LL_I2C_ClearFlag_ARLO(i2cHandle);
			SlaveAbortTransfer();
			CallError(Error::ArbitrationLost);
		}

		if (LL_I2C_IsActiveFlag_OVR(i2cHandle)) {
			LL_I2C_ClearFlag_OVR(i2cHandle);
			SlaveAbortTransfer();
			CallError(Error::OverUnderRun);
		}

		if (LL_I2C_IsActiveFlag_AF(i2cHandle)) {
			SlaveAcknowledgeFailure();
		}
	}



	// An error ends the transfer and any hold. A held ADDR is dropped here: it is cleared (SR1 then SR2) and the event interrupt is
	// re-enabled, so the next fresh match is served and the held one is not replayed. ST's HAL_I2C_EV_IRQHandler (stm32f1xx_hal_i2c.c),
	// in its slave branch, reads only SR1 when ErrorCode is set, so that SR2 does not clear ADDR in the error treatment. This port
	// clears ADDR on purpose, to drop the held match.
	// The error runs in the interrupt, which excludes ReleaseSlave's critical section on one core, so the flags need none here.
	// A replay that ReleaseSlave made pending holds the same ADDR as a hold does, so an error drops it the same way.
	inline void SlaveAbortTransfer() {
		LL_I2C_DisableIT_BUF(i2cHandle);
		slaveTransferIsRead = false;
		slaveReadEnded = false;

		if (slaveHoldRequested || slaveAddressReplayPending) {
			slaveHoldRequested = false;
			slaveAddressReplayPending = false;
			slaveInAddressMatch = false;
			LL_I2C_ClearFlag_ADDR(i2cHandle);
			LL_I2C_EnableIT_EVT(i2cHandle);
		}
	}



	// Starts an asynchronous transfer. A transfer that failed leaves the state at error, and a new transfer may start from it.
	ResultStatus StartAsync(uint8 device, uint16 address, uint8 addressSize, uint8 *buffer, uint32 size, bool isRead) {
		if (state == ResultStatus::busy || SlaveOwnsPort()) {
			return ResultStatus::busy;
		}

		state = ResultStatus::busy;
		deviceAddress = device;
		registerAddress = address;
		registerAddressSize = addressSize;
		registerBytesSent = 0;
		isReadTransfer = isRead;

		if (isRead) {
			rxDataNeed = size;
			rxDataCounter = 0;
			rxDataPointer = buffer;
			txDataNeed = 0;
			txDataCounter = 0;
			txDataPointer = nullptr;
			masterPhase = addressSize == 0 ? MasterPhase::ReadAddress : MasterPhase::WriteAddress;
		} else {
			rxDataNeed = 0;
			rxDataCounter = 0;
			rxDataPointer = nullptr;
			txDataNeed = size;
			txDataCounter = 0;
			txDataPointer = buffer;
			masterPhase = MasterPhase::WriteAddress;
		}

		if (!LL_I2C_IsEnabled(i2cHandle)) {
			LL_I2C_Enable(i2cHandle);
		}

		LL_I2C_DisableBitPOS(i2cHandle);
		LL_I2C_AcknowledgeNextData(i2cHandle, LL_I2C_ACK);
		LL_I2C_GenerateStartCondition(i2cHandle);

		LL_I2C_EnableIT_EVT(i2cHandle);
		LL_I2C_EnableIT_BUF(i2cHandle);
		LL_I2C_EnableIT_ERR(i2cHandle);

		return ResultStatus::ok;
	}



	void MasterIrqEvent() {
		if (LL_I2C_IsActiveFlag_SB(i2cHandle)) {
			SendDeviceAddress();
			return;
		}

		if (LL_I2C_IsActiveFlag_ADDR(i2cHandle)) {
			AddressAcknowledged();
			return;
		}

		switch (masterPhase) {
			case MasterPhase::Transmit:
				if (LL_I2C_IsActiveFlag_BTF(i2cHandle)) {
					TransmitBtf();
				} else if (LL_I2C_IsActiveFlag_TXE(i2cHandle)) {
					TransmitNext();
				}
			break;

			case MasterPhase::Receive:
				if (LL_I2C_IsActiveFlag_BTF(i2cHandle)) {
					ReceiveBtf();
				} else if (LL_I2C_IsActiveFlag_RXNE(i2cHandle)) {
					ReceiveNext();
				}
			break;

			default:
			break;
		}
	}



	// The device address goes out with the R/W bit: clear for write, set for read.
	void SendDeviceAddress() {
		if (masterPhase == MasterPhase::WriteAddress) {
			LL_I2C_TransmitData8(i2cHandle, static_cast<uint8>((deviceAddress << 1) & ~1U));
		} else if (masterPhase == MasterPhase::ReadAddress) {
			LL_I2C_TransmitData8(i2cHandle, static_cast<uint8>((deviceAddress << 1) | 1U));
		}
	}



	void AddressAcknowledged() {
		if (masterPhase == MasterPhase::WriteAddress) {
			LL_I2C_ClearFlag_ADDR(i2cHandle);
			masterPhase = MasterPhase::Transmit;
			return;
		}

		if (masterPhase == MasterPhase::ReadAddress) {
			PrepareReceive();
			masterPhase = MasterPhase::Receive;
			return;
		}

		// An address flag outside the address phases is stale. Clearing it stops the interrupt from firing again.
		LL_I2C_ClearFlag_ADDR(i2cHandle);
	}



	// Sets ACK, POS and the buffer interrupt for the number of bytes to read. The reference manual gives the order: for one
	// byte, NACK and then STOP after ADDR is cleared; for two bytes, NACK and POS before ADDR is cleared. For three or more,
	// the last three bytes are taken in the BTF handler, so the buffer interrupt is off for them.
	void PrepareReceive() {
		uint32 remaining = rxDataNeed - rxDataCounter;

		if (remaining == 1) {
			LL_I2C_AcknowledgeNextData(i2cHandle, LL_I2C_NACK);
			LL_I2C_EnableIT_BUF(i2cHandle);
		} else if (remaining == 2) {
			LL_I2C_AcknowledgeNextData(i2cHandle, LL_I2C_NACK);
			LL_I2C_EnableBitPOS(i2cHandle);
			LL_I2C_DisableIT_BUF(i2cHandle);
		} else if (remaining == 3) {
			LL_I2C_DisableIT_BUF(i2cHandle);
		} else {
			LL_I2C_EnableIT_BUF(i2cHandle);
		}

		LL_I2C_ClearFlag_ADDR(i2cHandle);

		if (remaining == 1) {
			LL_I2C_GenerateStopCondition(i2cHandle);
		}
	}



	// Sends the register address (high byte first), then the data. The last byte leaves the buffer empty, and the
	// interrupt is turned off there. BTF then ends a write with STOP, or a read with a repeated START.
	void TransmitNext() {
		if (!HasPendingTransmit()) {
			LL_I2C_DisableIT_BUF(i2cHandle);
			return;
		}

		LL_I2C_TransmitData8(i2cHandle, NextTransmitByte());

		if (!HasPendingTransmit()) {
			LL_I2C_DisableIT_BUF(i2cHandle);
		}
	}



	void TransmitBtf() {
		if (HasPendingTransmit()) {
			LL_I2C_TransmitData8(i2cHandle, NextTransmitByte());
			return;
		}

		if (isReadTransfer) {
			LL_I2C_GenerateStartCondition(i2cHandle);
			masterPhase = MasterPhase::ReadAddress;
			return;
		}

		LL_I2C_GenerateStopCondition(i2cHandle);
		CompleteTransfer();
	}



	void ReceiveNext() {
		uint32 remaining = rxDataNeed - rxDataCounter;

		if (remaining == 1) {
			ReadDataByte();
			CompleteTransfer();
			return;
		}

		if (remaining > 3) {
			ReadDataByte();
			if (rxDataNeed - rxDataCounter == 3) {
				LL_I2C_DisableIT_BUF(i2cHandle);
			}
			return;
		}

		// Two or three bytes are left to the BTF handler. The buffer interrupt is already off, so this is not reached.
		LL_I2C_DisableIT_BUF(i2cHandle);
	}



	// Reference manual sequence for the last bytes: with three left, NACK and read one; with two left, STOP and read both.
	void ReceiveBtf() {
		uint32 remaining = rxDataNeed - rxDataCounter;

		if (remaining == 3) {
			LL_I2C_AcknowledgeNextData(i2cHandle, LL_I2C_NACK);
			ReadDataByte();
			return;
		}

		if (remaining == 2) {
			LL_I2C_GenerateStopCondition(i2cHandle);
			ReadDataByte();
			ReadDataByte();
			CompleteTransfer();
			return;
		}

		ReadDataByte();
		if (rxDataNeed - rxDataCounter == 0) {
			CompleteTransfer();
		}
	}



	void ReadDataByte() {
		*rxDataPointer = LL_I2C_ReceiveData8(i2cHandle);
		rxDataPointer++;
		rxDataCounter++;
	}



	bool HasPendingTransmit() const {
		return registerBytesSent < registerAddressSize || txDataCounter < txDataNeed;
	}



	uint8 NextTransmitByte() {
		if (registerBytesSent < registerAddressSize) {
			uint8 shift = static_cast<uint8>(8 * (registerAddressSize - 1 - registerBytesSent));
			registerBytesSent++;
			return static_cast<uint8>(registerAddress >> shift);
		}

		uint8 value = *txDataPointer;
		txDataPointer++;
		txDataCounter++;
		return value;
	}



	void CompleteTransfer() {
		EndTransfer(ResultStatus::ready);

		if (onComplete != nullptr) {
			onComplete();
		}
	}



	// Turns the transfer interrupts off and sets the state the transfer ends in: ready, or error after a failed bus event.
	void EndTransfer(ResultStatus endState) {
		LL_I2C_DisableIT_EVT(i2cHandle);
		LL_I2C_DisableIT_BUF(i2cHandle);
		LL_I2C_DisableIT_ERR(i2cHandle);

		state = endState;
	}



	ResultStatus isBusyFlag(bool flagSet) {
		uint64 tickStart = System::GetMs();
		while (((i2cHandle->SR2 & I2C_SR2_BUSY) >> I2C_SR2_BUSY_Pos) == flagSet) {
			if (Ticks::Exceeded(System::GetMs(), tickStart, static_cast<uint64>(timeout))) {
				return ResultStatus::timeout;
			}
		}
		return ResultStatus::ok;
	}



	ResultStatus isSB_Flag(bool flagSet) {
		uint64 tickStart = System::GetMs();
		while (((i2cHandle->SR1 & I2C_SR1_SB) >> I2C_SR1_SB_Pos) == flagSet) {
			if (Ticks::Exceeded(System::GetMs(), tickStart, static_cast<uint64>(timeout))) {
				return ResultStatus::timeout;
			}
		}
		return ResultStatus::ok;
	}



	ResultStatus isAddressAF_Flag() {
		uint64 tickStart = System::GetMs();
		while (((i2cHandle->SR1 & I2C_SR1_ADDR) >> I2C_SR1_ADDR_Pos) == RESET) {
			if (((i2cHandle->SR1 & I2C_SR1_AF) >> I2C_SR1_AF_Pos) == SET) {
				i2cHandle->CR1 |= I2C_CR1_STOP;
				i2cHandle->SR1 &= ~I2C_SR1_AF;
				return ResultStatus::error;
			}

			if (Ticks::Exceeded(System::GetMs(), tickStart, static_cast<uint64>(timeout))) {
				return ResultStatus::timeout;
			}
		}
		return ResultStatus::ok;
	}



	ResultStatus isTXE_Flag() {
		uint64 tickStart = System::GetMs();
		while (((i2cHandle->SR1 & I2C_SR1_TXE) >> I2C_SR1_TXE_Pos) == RESET) {
			if (((i2cHandle->SR1 & I2C_SR1_AF) >> I2C_SR1_AF_Pos) == SET) {
				i2cHandle->SR1 &= ~I2C_SR1_AF;
				return ResultStatus::error;
			}

			if (Ticks::Exceeded(System::GetMs(), tickStart, static_cast<uint64>(timeout))) {
				return ResultStatus::timeout;
			}
		}
		return ResultStatus::ok;
	}



	ResultStatus isRXNE_Flag() {
		uint64 tickStart = System::GetMs();
		while (((i2cHandle->SR1 & I2C_SR1_RXNE) >> I2C_SR1_RXNE_Pos) == RESET) {
			if (((i2cHandle->SR1 & I2C_SR1_STOPF) >> I2C_SR1_STOPF_Pos) == SET) {
				i2cHandle->SR1 &= ~I2C_SR1_STOPF;
				return ResultStatus::error;
			}

			if (Ticks::Exceeded(System::GetMs(), tickStart, static_cast<uint64>(timeout))) {
				return ResultStatus::timeout;
			}
		}
		return ResultStatus::ok;
	}



	ResultStatus isBTF_Flag(bool flagSet) {
		uint64 tickStart = System::GetMs();
		while (((i2cHandle->SR1 & I2C_SR1_BTF) >> I2C_SR1_BTF_Pos) == flagSet) {
			if (Ticks::Exceeded(System::GetMs(), tickStart, static_cast<uint64>(timeout))) {
				return ResultStatus::timeout;
			}
		}
		return ResultStatus::ok;
	}



	ResultStatus isBTF_FlagTimeOut() {
		uint64 tickStart = System::GetMs();
		while (((i2cHandle->SR1 & I2C_SR1_BTF) >> I2C_SR1_BTF_Pos) == RESET) {
			if (((i2cHandle->SR1 & I2C_SR1_AF) >> I2C_SR1_AF_Pos) != 0) {
				return ResultStatus::error;
			}

			if (Ticks::Exceeded(System::GetMs(), tickStart, static_cast<uint64>(timeout))) {
				return ResultStatus::timeout;
			}
		}
		return ResultStatus::ok;
	}



	// Write phase of a read: START, device address for write, and the register address. Then BTF is waited for, so the last
	// register byte has left the shift register, and a repeated START sends the device address for read. The reference manual
	// gives this order for both register sizes.
	ResultStatus RequestMemoryRead(uint8 deviceAddress, uint16 memAddress, uint8 memAddressSize) {
		i2cHandle->CR1 |= I2C_CR1_ACK;

		ResultStatus status = RequestMemoryWrite(deviceAddress, memAddress, memAddressSize);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = isBTF_FlagTimeOut();
		if (status != ResultStatus::ok) {
			if (status == ResultStatus::error) {
				i2cHandle->CR1 |= I2C_CR1_STOP;
			}
			return status;
		}

		i2cHandle->CR1 |= I2C_CR1_START;

		if (isSB_Flag(RESET) != ResultStatus::ok) {
			if ((i2cHandle->CR1 & I2C_CR1_START) == I2C_CR1_START) {
				return ResultStatus::error;
			}
			return ResultStatus::timeout;
		}

		i2cHandle->DR = static_cast<uint8>((deviceAddress << 1) | 1U);

		return isAddressAF_Flag();
	}



	ResultStatus RequestMemoryWrite(uint8 deviceAddress, uint16 memAddress, uint8 memAddressSize) {
		i2cHandle->CR1 |= I2C_CR1_START;

		if (isSB_Flag(RESET) != ResultStatus::ok) {
			if ((i2cHandle->CR1 & I2C_CR1_START) == I2C_CR1_START) {
				return ResultStatus::error;
			}
			return ResultStatus::timeout;
		}

		i2cHandle->DR = static_cast<uint8>((deviceAddress << 1) & ~1U);

		ResultStatus status = isAddressAF_Flag();
		if (status != ResultStatus::ok) {
			return status;
		}

		(void) i2cHandle->SR1;
		(void) i2cHandle->SR2;

		status = isTXE_Flag();
		if (status != ResultStatus::ok) {
			if (status == ResultStatus::error) {
				i2cHandle->CR1 |= I2C_CR1_STOP;
			}
			return status;
		}

		if (memAddressSize == 1) {
			i2cHandle->DR = ByteConverter::GetLow(memAddress);
		} else {
			i2cHandle->DR = ByteConverter::GetHigh(memAddress);

			status = isTXE_Flag();
			if (status != ResultStatus::ok) {
				if (status == ResultStatus::error) {
					i2cHandle->CR1 |= I2C_CR1_STOP;
				}
				return status;
			}

			i2cHandle->DR = ByteConverter::GetLow(memAddress);

			status = isTXE_Flag();
			if (status != ResultStatus::ok) {
				if (status == ResultStatus::error) {
					i2cHandle->CR1 |= I2C_CR1_STOP;
				}
				return status;
			}
		}
		return ResultStatus::ok;
	}



	// The recovery itself: the peripheral is disabled, the lines are driven by hand in the order of the erratum, and the peripheral is reset
	// and enabled again on success. A line that does not follow returns error with the peripheral disabled and the pins as outputs.
	template<typename PinAdapter>
	ResultStatus RecoverLines(PinAdapter &scl, PinAdapter &sda) {
		LL_I2C_Disable(i2cHandle);

		typename PinAdapter::Parameters output;
		output.mode = PinAdapter::Mode::OpenDrain;
		output.pull = PinAdapter::Pull::None;
		output.speed = PinAdapter::Speed::Medium;
		scl.SetParameters(output);
		sda.SetParameters(output);

		scl.SetState(true);
		sda.SetState(true);
		if (!LevelFollows(scl, true) || !LevelFollows(sda, true)) {
			return ResultStatus::error;
		}

		sda.SetState(false);
		if (!LevelFollows(sda, false)) {
			return ResultStatus::error;
		}

		scl.SetState(false);
		if (!LevelFollows(scl, false)) {
			return ResultStatus::error;
		}

		scl.SetState(true);
		if (!LevelFollows(scl, true)) {
			return ResultStatus::error;
		}

		sda.SetState(true);
		if (!LevelFollows(sda, true)) {
			return ResultStatus::error;
		}

		LL_I2C_EnableReset(i2cHandle);
		LL_I2C_DisableReset(i2cHandle);

		typename PinAdapter::Parameters alternate;
		alternate.mode = PinAdapter::Mode::AlternateOpenDrain;
		alternate.pull = PinAdapter::Pull::None;
		alternate.speed = PinAdapter::Speed::Medium;
		scl.SetParameters(alternate);
		sda.SetParameters(alternate);

		LL_I2C_Enable(i2cHandle);
		return ResultStatus::ok;
	}



	template<typename PinAdapter>
	static bool LevelFollows(PinAdapter &gpio, bool level) {
		for (uint32 read = 0; read < levelPollLimit; read++) {
			if (gpio.GetState() == level) {
				return true;
			}
		}

		return false;
	}
};
