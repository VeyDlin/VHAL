#pragma once
#include <Adapter/I2cAdapter.h>
#include <Utilities/Data/ByteConverter.h>
#include <Utilities/Time/Ticks.h>


using AI2c = class I2cAdapter001;


// Slave mode (Parameters::mode Slave) on the ENS001 I2C block (RM ENS001 chapter 12, p.113-126). Verified on the simulator only: no
// ENS001 board is at hand.
//   - The block cannot hold the bus. ADDR is cleared by reading SR (p.116-117), and the interrupt must read SR to learn what happened,
//     so the clock cannot stay stretched while software decides. SupportsSlaveHold() is false and HoldSlave() returns notSupported,
//     inside onSlaveAddressMatch and outside it. ReleaseSlave() returns ok and does nothing.
//   - SetParameters returns busy while a listen is armed, since its software reset would stop the listen.
//   - Because of that, an I2cRegisterView on this port needs CommitInInterrupt = true.
//   - onSlaveAddressMatch(isRead) runs on each match, with the direction from SR TRA (p.124-125), and BUF_INTEN is enabled after it
//     returns. onSlaveRead on RXNE (p.117), onSlaveWrite on TXE (p.116), onSlaveStop(wasRead) and onSlaveEndTransfer on each STOPF.
//   - A master NACK after a read raises AF. That is the normal end of the read: Stop(true) and EndTransfer, with no error.
//   - BERR, ARLO and OVR abort the transfer and report onError. The listen stays armed.
//   - AF, STOPF, OVR, ARLO and BERR are marked RC_W0 (p.124-125), a term the datasheet does not define. The clears are a write to
//     I2C_STS_CLR, as the master path does. The adapter assumes the write clears only the bits written as 1, and hardware must confirm it.
//   - One status read per interrupt entry. That read clears ADDR, so the entry acts on every flag it shows: errors, then the current
//     transfer's data and AF, then STOPF, then ADDR. A slave's IrqErrorHandler runs the same dispatch, not a second read.
//   - NOSTRETCH (CR1 bit 2, p.121-122) follows Parameters::clockStretching. The datasheet facts give no timing reason to refuse a slave
//     without stretching, so it is accepted. Its timing is not verified. Duty: with no stretching, a slave transmitter must load each
//     byte before the master clocks it, or the master reads a stale byte. The port holds nothing, so the adapter's onSlaveWrite must
//     return the next byte in time.

class I2cAdapter001 : public I2cAdapter<CMSDK_I2C_TypeDef> {
public:
	I2cAdapter001() { }
	I2cAdapter001(CMSDK_I2C_TypeDef *i2c, uint32 busClockHz):I2cAdapter(i2c, busClockHz) { }


	~I2cAdapter001() {
		if(peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}



	// Turns the peripheral off. The device header names no reset bit for this block, so the registers the adapter writes are put
	// back instead: a running asynchronous transfer ends with a STOP, the event, error and buffer interrupts are disabled, and PE
	// is cleared. The clock gate (APB_CLKEN bits 4 and 5) stays on, because the BSP owns the clock.
	virtual ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		if(state == ResultStatus::busy) {
			i2cHandle->I2C_CR1 |= (1 << 4); // STOP
		}
		i2cHandle->I2C_CR2 &= ~((1 << 7) | (1 << 6) | (1 << 8)); // EVT_INTEN, ERR_INTEN, BUF_INTEN
		i2cHandle->I2C_CR1 &= ~(1 << 0); // PE

		asyncDirection = AsyncDirection::Transmit;
		asyncPhase = AsyncPhase::Start;
		asyncRegAddrBytesSent = 0;
		deviceAddress = 0;
		registerAddress = 0;
		registerAddressSize = 0;
		rxDataNeed = 0;
		rxDataCounter = 0;
		rxDataPointer = nullptr;
		txDataNeed = 0;
		txDataCounter = 0;
		txDataPointer = nullptr;
		state = ResultStatus::ready;
		slaveListening = false;
		slaveTransferOpen = false;
		slaveTransferIsRead = false;
		slaveReadEnded = false;

		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}



	virtual void IrqEventHandler() override {
		uint32 sts = i2cHandle->I2C_STS; // reading SR clears ADDR (p.116-117)

		if (parameters.mode == Mode::Slave) {
			SlaveIrqEvent(sts);
			return;
		}

		if (sts & (1 << 8)) {  // BUS_ERR
			i2cHandle->I2C_STS_CLR = (1 << 8);
			CallError(Error::MisplacedStartStop);
			return;
		}

		if (sts & (1 << 9)) {  // ARB_LOST
			i2cHandle->I2C_STS_CLR = (1 << 9);
			CallError(Error::ArbitrationLost);
			return;
		}

		if (sts & (1 << 10)) { // ACK_FAIL
			i2cHandle->I2C_STS_CLR = (1 << 10);
			CallError(Error::AcknowledgeFailure);
			return;
		}

		if (sts & (1 << 11)) { // OVR
			i2cHandle->I2C_STS_CLR = (1 << 11);
			CallError(Error::OverUnderRun);
			return;
		}

		MasterIrqEvent(sts);
	}



	virtual void IrqErrorHandler() override {
		// A slave's error vector runs the same dispatch as its event vector: one status read, which acts on every flag it shows. A second
		// read here could find ADDR already cleared by the first, so the slave does not read SR on this path.
		if (parameters.mode == Mode::Slave) {
			IrqEventHandler();
			return;
		}

		uint32 sts = i2cHandle->I2C_STS;

		if (sts & (1 << 8)) {  // BUS_ERR
			i2cHandle->I2C_STS_CLR = (1 << 8);
			CallError(Error::MisplacedStartStop);
		}

		if (sts & (1 << 9)) {  // ARB_LOST
			i2cHandle->I2C_STS_CLR = (1 << 9);
			CallError(Error::ArbitrationLost);
		}

		if (sts & (1 << 10)) { // ACK_FAIL
			i2cHandle->I2C_STS_CLR = (1 << 10);
			CallError(Error::AcknowledgeFailure);
		}

		if (sts & (1 << 11)) { // OVR
			i2cHandle->I2C_STS_CLR = (1 << 11);
			CallError(Error::OverUnderRun);
		}

		// Disable interrupts and generate STOP
		i2cHandle->I2C_CR2 &= ~((1 << 7) | (1 << 6) | (1 << 8));
		i2cHandle->I2C_CR1 |= (1 << 4); // STOP
		state = ResultStatus::error;
	}



public:
	// The software reset in Initialization would stop an armed listen, so a listen refuses SetParameters with busy until it stops.
	virtual ResultStatus SetParameters(Parameters val) override {
		System::CriticalSection(true);
		bool listening = slaveListening;
		System::CriticalSection(false);

		if (listening) {
			return ResultStatus::busy;
		}

		return I2cAdapter::SetParameters(val);
	}



	// Answers the own address (ACK) and enables the event and error interrupts. The buffer interrupt stays off until the address-match
	// callback has returned (SlaveAddressMatch). A port that SetParameters has not configured, or that is a master, has no listen.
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



	// Turns EVT, BUF and ERR off and clears ACK in one critical section, so the interrupt cannot run between the enables and the flag.
	// Called inside onSlaveAddressMatch it leaves nothing armed: SlaveAddressMatch then enables no buffer interrupt.
	virtual ResultStatus StopSlaveListen() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		System::CriticalSection(true);
		i2cHandle->I2C_CR2 &= ~(interruptEvent | interruptBuffer | interruptError);
		i2cHandle->I2C_CR1 &= ~controlAcknowledge;
		slaveListening = false;
		slaveTransferOpen = false;
		System::CriticalSection(false);

		return ResultStatus::ok;
	}



	// The ENS001 cannot hold the bus: ADDR is cleared by the SR read that the interrupt makes (p.116-117), so there is no stretch to keep.
	virtual bool SupportsSlaveHold() const override {
		return false;
	}



	// Not supported on this port (see the header comment). Inside onSlaveAddressMatch it is notSupported too.
	virtual ResultStatus HoldSlave() override {
		return ResultStatus::notSupported;
	}



	// Nothing is held, so there is nothing to release. Returns ok and changes nothing.
	virtual ResultStatus ReleaseSlave() override {
		return ResultStatus::ok;
	}



	virtual ResultStatus CheckDevice(uint8 /*deviceAddress*/, uint16 /*repeat*/) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (SlaveOwnsPort()) {
			return ResultStatus::busy;
		}

		return ResultStatus::notSupported;
	}


	virtual ResultStatus CheckDeviceAsync(uint8 /*deviceAddress*/, uint16 /*repeat*/) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (SlaveOwnsPort()) {
			return ResultStatus::busy;
		}

		return ResultStatus::notSupported;
	}


	virtual Result<uint8> Scan(uint8 * /*listBuffer*/, uint8 /*size*/) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (SlaveOwnsPort()) {
			return ResultStatus::busy;
		}

		return ResultStatus::notSupported;
	}


	virtual Result<uint8> ScanAsync(uint8 * /*listBuffer*/, uint8 /*size*/) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (SlaveOwnsPort()) {
			return ResultStatus::busy;
		}

		return ResultStatus::notSupported;
	}



private:
	enum class AsyncDirection { Transmit, Receive };
	enum class AsyncPhase { Start, AddressWrite, RegAddr, Data, Restart, AddressRead, DataRead };

	AsyncDirection asyncDirection = AsyncDirection::Transmit;
	AsyncPhase asyncPhase = AsyncPhase::Start;
	uint8 asyncRegAddrBytesSent = 0;

	// SR bits (p.124-125) and CR1 and CR2 bits (p.121-123) that the slave uses.
	constexpr static uint32 statusAddressMatch = 1U << 1;
	constexpr static uint32 statusStopDetected = 1U << 4;
	constexpr static uint32 statusRxNotEmpty = 1U << 5;
	constexpr static uint32 statusTxEmpty = 1U << 6;
	constexpr static uint32 statusBusError = 1U << 8;
	constexpr static uint32 statusArbitrationLost = 1U << 9;
	constexpr static uint32 statusAcknowledgeFailure = 1U << 10;
	constexpr static uint32 statusOverrun = 1U << 11;
	constexpr static uint32 statusTransmitter = 1U << 14;
	constexpr static uint32 controlAcknowledge = 1U << 5;
	constexpr static uint32 interruptError = 1U << 6;
	constexpr static uint32 interruptEvent = 1U << 7;
	constexpr static uint32 interruptBuffer = 1U << 8;

	// Slave state, shared between the interrupt and StopSlaveListen, so each is volatile. The direction is taken from TRA at the address
	// match and stored: the STOP and the AF use the stored value.
	volatile bool slaveTransferIsRead = false;
	// A match was served and its Stop has not been reported yet. An error or a Stop closes it.
	volatile bool slaveTransferOpen = false;
	// An acknowledge failure ended a read and reported its Stop, so the STOPF that follows reports nothing.
	volatile bool slaveReadEnded = false;
	// Set by StartSlaveListen and cleared by StopSlaveListen. A callback can stop the listen, so the interrupt reads it.
	volatile bool slaveListening = false;


	inline void AsyncComplete() {
		// Disable all I2C interrupts
		i2cHandle->I2C_CR2 &= ~((1 << 7) | (1 << 6) | (1 << 8));
		state = ResultStatus::ready;

		if (onComplete) {
			onComplete();
		}
	}


	inline void AsyncError() {
		i2cHandle->I2C_CR1 |= (1 << 4); // STOP
		// Disable all I2C interrupts
		i2cHandle->I2C_CR2 &= ~((1 << 7) | (1 << 6) | (1 << 8));
		state = ResultStatus::error;
	}


	// Serves the event interrupt of a slave listen from one status read. The read clears ADDR (p.116-117), so every flag it shows is acted
	// on here, in this order: (a) errors abort the current transfer and report onError; (b) the current transfer's data goes on, and AF
	// ends a read; (c) STOPF ends the current transfer; (d) ADDR is the new match, served last, with the direction of this read's TRA.
	// A STOPF that comes with ADDR and no open transfer ends the match it came with, as a probe does. A stopped listen runs nothing.
	inline void SlaveIrqEvent(uint32 sts) {
		if (!slaveListening) {
			return;
		}

		bool transferOpenAtEntry = slaveTransferOpen;
		bool stopDetected = (sts & statusStopDetected) != 0U;
		bool stopConsumed = false;

		bool aborted = SlaveErrorHandler(sts);

		if (!aborted) {
			SlaveDataTransfer(sts);
		}

		if (stopDetected) {
			i2cHandle->I2C_STS_CLR = statusStopDetected;

			if (!aborted && slaveTransferOpen) {
				SlaveEndTransfer();
				stopConsumed = true;
			} else if (slaveReadEnded) {
				slaveReadEnded = false;
				stopConsumed = true;
			}
		}

		if (sts & statusAddressMatch) {
			SlaveAddressMatch((sts & statusTransmitter) != 0U);

			if (stopDetected && !stopConsumed && !aborted && !transferOpenAtEntry && slaveListening) {
				SlaveEndTransfer();
			}
		}
	}



	// (b) The current transfer's data. A read sends the next byte on TXE, and a write takes one on RXNE (p.116-117). AF ends a read with
	// Stop(true) and EndTransfer. A write's AF only clears.
	inline void SlaveDataTransfer(uint32 sts) {
		if (slaveTransferOpen) {
			if (slaveTransferIsRead) {
				if (sts & statusTxEmpty) {
					i2cHandle->I2C_DR = CallSlaveWrite();
				}
			} else if (sts & statusRxNotEmpty) {
				CallSlaveRead(static_cast<uint8>(i2cHandle->I2C_DR));
			}
		}

		if (sts & statusAcknowledgeFailure) {
			SlaveAcknowledgeFailure();
		}
	}



	// (d) The address match. The callback runs first, with no data interrupt enabled. A stop inside it has already left the listen off, and
	// then nothing is enabled. Otherwise the buffer interrupt goes on, and the data flows.
	inline void SlaveAddressMatch(bool isRead) {
		slaveTransferIsRead = isRead;
		slaveTransferOpen = true;
		slaveReadEnded = false;

		CallSlaveAddressMatch(isRead);

		if (!slaveListening) {
			return;
		}

		i2cHandle->I2C_CR2 |= interruptBuffer;
	}



	// Ends the open transfer: the buffer interrupt goes off, then Stop with the stored direction and EndTransfer.
	inline void SlaveEndTransfer() {
		i2cHandle->I2C_CR2 &= ~interruptBuffer;
		slaveTransferOpen = false;
		CallSlaveStop(slaveTransferIsRead);
		CallSlaveEndTransfer();
	}



	// The master's NACK after its last byte raises AF, the normal end of a read (p.116): the AF clear, then Stop(true) and EndTransfer, with no
	// error. The clear is a write to I2C_STS_CLR, as the master path does. The datasheet marks AF RC_W0 without defining that, so hardware
	// has not confirmed it. A write's AF only clears.
	inline void SlaveAcknowledgeFailure() {
		i2cHandle->I2C_STS_CLR = statusAcknowledgeFailure;

		if (!slaveTransferIsRead || !slaveTransferOpen) {
			return;
		}

		slaveReadEnded = true;
		SlaveEndTransfer();
	}



	// (a) The slave's errors. A bus error, an arbitration loss or an overrun is cleared, aborts the open transfer and reports onError. The
	// listen stays armed, so the next match is served. Returns whether an error was present, so the data and Stop of the aborted transfer
	// are not reported. An acknowledge failure is not an error here (SlaveAcknowledgeFailure).
	inline bool SlaveErrorHandler(uint32 sts) {
		bool aborted = false;

		if (sts & statusBusError) {
			i2cHandle->I2C_STS_CLR = statusBusError;
			SlaveAbortTransfer();
			CallError(Error::MisplacedStartStop);
			aborted = true;
		}

		if (sts & statusArbitrationLost) {
			i2cHandle->I2C_STS_CLR = statusArbitrationLost;
			SlaveAbortTransfer();
			CallError(Error::ArbitrationLost);
			aborted = true;
		}

		if (sts & statusOverrun) {
			i2cHandle->I2C_STS_CLR = statusOverrun;
			SlaveAbortTransfer();
			CallError(Error::OverUnderRun);
			aborted = true;
		}

		return aborted;
	}



	// An error ends the open transfer with no Stop: the buffer interrupt goes off and the direction is dropped. The event and error
	// interrupts stay on, so the listen serves the next match.
	inline void SlaveAbortTransfer() {
		i2cHandle->I2C_CR2 &= ~interruptBuffer;
		slaveTransferOpen = false;
		slaveTransferIsRead = false;
		slaveReadEnded = false;
	}



	// Arms the listen: ACK on, and the event and error interrupts on. The buffer interrupt stays off until an address match is served.
	void RearmSlaveListen() {
		i2cHandle->I2C_CR1 |= controlAcknowledge;
		i2cHandle->I2C_CR2 |= interruptEvent | interruptError;
	}



	// A slave-mode port is not a master: a master transfer on it is refused with busy.
	bool SlaveOwnsPort() const {
		return parameters.mode == Mode::Slave;
	}


	inline void MasterIrqEvent(uint32 sts) {
		// START bit sent
		if (sts & (1 << 0)) {
			if (asyncPhase == AsyncPhase::Start || asyncPhase == AsyncPhase::AddressWrite || asyncPhase == AsyncPhase::RegAddr) {
				// Send device address + Write
				i2cHandle->I2C_DR = (deviceAddress << 1) & ~1U;
				asyncPhase = AsyncPhase::AddressWrite;
			} else if (asyncPhase == AsyncPhase::Restart || asyncPhase == AsyncPhase::AddressRead) {
				// Send device address + Read
				i2cHandle->I2C_DR = (deviceAddress << 1) | 1U;
				asyncPhase = AsyncPhase::AddressRead;
			}
			return;
		}

		// ADDR cleared (address sent + ACK received)
		if (sts & (1 << 1)) {
			(void)i2cHandle->I2C_STS; // Clear ADDR

			if (asyncPhase == AsyncPhase::AddressWrite) {
				asyncPhase = AsyncPhase::RegAddr;
				asyncRegAddrBytesSent = 0;
			} else if (asyncPhase == AsyncPhase::AddressRead) {
				asyncPhase = AsyncPhase::DataRead;
				if (rxDataNeed == 1) {
					i2cHandle->I2C_CR1 &= ~(1 << 5); // Clear ACK
					i2cHandle->I2C_CR1 |= (1 << 4);   // STOP
				}
			}
			return;
		}

		// TXE - transmit buffer empty
		if (sts & (1 << 6)) {
			if (asyncPhase == AsyncPhase::RegAddr) {
				// Send register address bytes
				if (asyncRegAddrBytesSent < registerAddressSize) {
					if (registerAddressSize == 2 && asyncRegAddrBytesSent == 0) {
						i2cHandle->I2C_DR = ByteConverter::GetHigh(registerAddress);
					} else {
						i2cHandle->I2C_DR = ByteConverter::GetLow(registerAddress);
					}
					asyncRegAddrBytesSent++;
				} else {
					if (asyncDirection == AsyncDirection::Transmit) {
						asyncPhase = AsyncPhase::Data;
						// Send first data byte
						if (txDataCounter < txDataNeed) {
							i2cHandle->I2C_DR = *txDataPointer++;
							txDataCounter++;
						}
					} else {
						// For read: generate RESTART
						asyncPhase = AsyncPhase::Restart;
						i2cHandle->I2C_CR1 |= (1 << 3); // START (repeated)
					}
				}
			} else if (asyncPhase == AsyncPhase::Data) {
				if (txDataCounter < txDataNeed) {
					i2cHandle->I2C_DR = *txDataPointer++;
					txDataCounter++;
				}
			}
			return;
		}

		// BTF - byte transfer finished
		if (sts & (1 << 2)) {
			if (asyncPhase == AsyncPhase::Data && txDataCounter >= txDataNeed) {
				// All data sent, generate STOP
				i2cHandle->I2C_CR1 |= (1 << 4); // STOP
				AsyncComplete();
			}
			return;
		}

		// RXNE - receive buffer not empty
		if (sts & (1 << 5)) {
			if (asyncPhase == AsyncPhase::DataRead) {
				*rxDataPointer++ = (uint8)i2cHandle->I2C_DR;
				rxDataCounter++;

				if (rxDataCounter >= rxDataNeed) {
					AsyncComplete();
				} else if (rxDataCounter == rxDataNeed - 1) {
					// NACK + STOP for last byte
					i2cHandle->I2C_CR1 &= ~(1 << 5); // Clear ACK
					i2cHandle->I2C_CR1 |= (1 << 4);   // STOP
				}
			}
			return;
		}
	}



	// Wait for a specific STS bit to be set, with timeout
	inline ResultStatus WaitFlag(uint32 flag) {
		uint32 tickStart = System::GetTick32();
		while (!(i2cHandle->I2C_STS & flag)) {
			if (Ticks::Exceeded(System::GetTick32(), tickStart, timeout)) {
				return ResultStatus::timeout;
			}
		}
		return ResultStatus::ok;
	}


	// Wait for a specific STS bit to be cleared, with timeout
	inline ResultStatus WaitFlagClear(uint32 flag) {
		uint32 tickStart = System::GetTick32();
		while (i2cHandle->I2C_STS & flag) {
			if (Ticks::Exceeded(System::GetTick32(), tickStart, timeout)) {
				return ResultStatus::timeout;
			}
		}
		return ResultStatus::ok;
	}


	// Check for error flags in STS register
	inline ResultStatus CheckErrors() {
		uint32 sts = i2cHandle->I2C_STS;

		if (sts & (1 << 10)) { // ACK_FAIL
			i2cHandle->I2C_STS_CLR = (1 << 10);
			i2cHandle->I2C_CR1 |= (1 << 4); // STOP
			return ResultStatus::error;
		}

		if (sts & (1 << 8)) { // BUS_ERR
			i2cHandle->I2C_STS_CLR = (1 << 8);
			return ResultStatus::error;
		}

		if (sts & (1 << 9)) { // ARB_LOST
			i2cHandle->I2C_STS_CLR = (1 << 9);
			return ResultStatus::error;
		}

		return ResultStatus::ok;
	}


	// Wait for TXE flag with error checking
	inline ResultStatus WaitTxe() {
		uint32 tickStart = System::GetTick32();
		while (!(i2cHandle->I2C_STS & (1 << 6))) { // TXE
			if (CheckErrors() != ResultStatus::ok) {
				return ResultStatus::error;
			}
			if (Ticks::Exceeded(System::GetTick32(), tickStart, timeout)) {
				return ResultStatus::timeout;
			}
		}
		return ResultStatus::ok;
	}


	// Wait for RXNE flag with error checking
	inline ResultStatus WaitRxne() {
		uint32 tickStart = System::GetTick32();
		while (!(i2cHandle->I2C_STS & (1 << 5))) { // RXNE
			if (CheckErrors() != ResultStatus::ok) {
				return ResultStatus::error;
			}
			if (Ticks::Exceeded(System::GetTick32(), tickStart, timeout)) {
				return ResultStatus::timeout;
			}
		}
		return ResultStatus::ok;
	}


	// Wait for BTF (Byte Transfer Finished) flag
	inline ResultStatus WaitBtf() {
		uint32 tickStart = System::GetTick32();
		while (!(i2cHandle->I2C_STS & (1 << 2))) { // BTF
			if (CheckErrors() != ResultStatus::ok) {
				return ResultStatus::error;
			}
			if (Ticks::Exceeded(System::GetTick32(), tickStart, timeout)) {
				return ResultStatus::timeout;
			}
		}
		return ResultStatus::ok;
	}


	// Wait for bus not busy
	inline ResultStatus WaitBusNotBusy() {
		uint32 tickStart = System::GetTick32();
		while (i2cHandle->I2C_STS & (1 << 13)) { // BUSY
			if (Ticks::Exceeded(System::GetTick32(), tickStart, timeout)) {
				return ResultStatus::timeout;
			}
		}
		return ResultStatus::ok;
	}



private:
	inline void OnEnableClock() {
#ifdef CMSDK_I2C0
		if (i2cHandle == CMSDK_I2C0) {
			CMSDK_SYSCON->APB_CLKEN |= (1 << 4);
			return;
		}
#endif
#ifdef CMSDK_I2C1
		if (i2cHandle == CMSDK_I2C1) {
			CMSDK_SYSCON->APB_CLKEN |= (1 << 5);
			return;
		}
#endif
	}


protected:
	virtual ResultStatus Initialization() override {
		OnEnableClock();

		auto status = BeforeInitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		// Software reset. It clears the listen enables, so a listen has to be started again after it.
		i2cHandle->I2C_CR1 |= (1 << 15);  // SWRST
		i2cHandle->I2C_CR1 &= ~(1 << 15); // Release SWRST
		slaveListening = false;
		slaveTransferOpen = false;
		slaveTransferIsRead = false;
		slaveReadEnded = false;

		// Set speed selection in CR2 (ENS001 uses predefined speed constants)
		uint32 speedSel = 0x9; // Default: 100 kHz
		switch (parameters.speed) {
			case Speed::Low:      speedSel = 0x0;  break; // 10 kHz
			case Speed::Standard: speedSel = 0x9;  break; // 100 kHz
			case Speed::Fast:     speedSel = 0x27; break; // 400 kHz
			case Speed::FastPlus: speedSel = 0x2E; break; // 1500 kHz (closest high mode)
		}
		i2cHandle->I2C_CR2 = (i2cHandle->I2C_CR2 & ~0x3F) | (speedSel & 0x3F);

		// Configure clock stretching
		if (!parameters.clockStretching) {
			i2cHandle->I2C_CR1 |= (1 << 2); // NOSTRETCH
		} else {
			i2cHandle->I2C_CR1 &= ~(1 << 2);
		}

		// The own address goes in OAR bits 7:1 (p.120), so the 7-bit address is shifted.
		i2cHandle->I2C_OAR = static_cast<uint32>(parameters.slaveAddress) << 1U;

		// Enable ACK
		i2cHandle->I2C_CR1 |= (1 << 5); // ACK

		// Enable peripheral
		i2cHandle->I2C_CR1 |= (1 << 0); // PE

		return AfterInitialization();
	}



public:
	virtual ResultStatus WriteByteArray(uint8 device, uint16 address, uint8 addressSize, uint8 *writeData, uint32 dataSize) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (SlaveOwnsPort()) {
			return ResultStatus::busy;
		}

		// Wait for bus not busy
		if (WaitBusNotBusy() != ResultStatus::ok) {
			return ResultStatus::busy;
		}

		// Ensure peripheral is enabled
		if (!(i2cHandle->I2C_CR1 & (1 << 0))) {
			i2cHandle->I2C_CR1 |= (1 << 0); // PE
		}

		// Enable ACK
		i2cHandle->I2C_CR1 |= (1 << 5); // ACK

		// Generate START
		i2cHandle->I2C_CR1 |= (1 << 3); // START
		if (WaitFlag(1 << 0) != ResultStatus::ok) { // STARTBIT
			return ResultStatus::error;
		}

		// Send device address + Write (bit 0 = 0)
		i2cHandle->I2C_DR = (device << 1) & ~1U;
		if (WaitFlag(1 << 1) != ResultStatus::ok) { // ADDR
			i2cHandle->I2C_CR1 |= (1 << 4); // STOP
			return ResultStatus::error;
		}
		// Clear ADDR by reading STS
		(void)i2cHandle->I2C_STS;

		// Send register address bytes
		if (addressSize >= 2) {
			if (WaitTxe() != ResultStatus::ok) {
				i2cHandle->I2C_CR1 |= (1 << 4); // STOP
				return ResultStatus::error;
			}
			i2cHandle->I2C_DR = ByteConverter::GetHigh(address);
		}
		if (addressSize >= 1) {
			if (WaitTxe() != ResultStatus::ok) {
				i2cHandle->I2C_CR1 |= (1 << 4); // STOP
				return ResultStatus::error;
			}
			i2cHandle->I2C_DR = ByteConverter::GetLow(address);
		}

		// Send data bytes
		while (dataSize > 0) {
			if (WaitTxe() != ResultStatus::ok) {
				i2cHandle->I2C_CR1 |= (1 << 4); // STOP
				return ResultStatus::error;
			}
			i2cHandle->I2C_DR = *writeData;
			writeData++;
			dataSize--;

			// If BTF is set and more data, write next byte immediately
			if ((i2cHandle->I2C_STS & (1 << 2)) && (dataSize != 0)) {
				i2cHandle->I2C_DR = *writeData;
				writeData++;
				dataSize--;
			}
		}

		// Wait for BTF before STOP
		if (WaitBtf() != ResultStatus::ok) {
			i2cHandle->I2C_CR1 |= (1 << 4); // STOP
			return ResultStatus::error;
		}

		// Generate STOP
		i2cHandle->I2C_CR1 |= (1 << 4); // STOP

		return ResultStatus::ok;
	}



	virtual ResultStatus ReadByteArray(uint8 device, uint16 address, uint8 addressSize, uint8 *readData, uint32 dataSize) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (SlaveOwnsPort()) {
			return ResultStatus::busy;
		}

		// Wait for bus not busy
		if (WaitBusNotBusy() != ResultStatus::ok) {
			return ResultStatus::busy;
		}

		// Ensure peripheral is enabled
		if (!(i2cHandle->I2C_CR1 & (1 << 0))) {
			i2cHandle->I2C_CR1 |= (1 << 0); // PE
		}

		// Enable ACK
		i2cHandle->I2C_CR1 |= (1 << 5); // ACK

		// Generate START
		i2cHandle->I2C_CR1 |= (1 << 3); // START
		if (WaitFlag(1 << 0) != ResultStatus::ok) { // STARTBIT
			return ResultStatus::error;
		}

		// Send device address + Write (for register address phase)
		i2cHandle->I2C_DR = (device << 1) & ~1U;
		if (WaitFlag(1 << 1) != ResultStatus::ok) { // ADDR
			i2cHandle->I2C_CR1 |= (1 << 4); // STOP
			return ResultStatus::error;
		}
		// Clear ADDR
		(void)i2cHandle->I2C_STS;

		// Send register address bytes
		if (addressSize >= 2) {
			if (WaitTxe() != ResultStatus::ok) {
				i2cHandle->I2C_CR1 |= (1 << 4); // STOP
				return ResultStatus::error;
			}
			i2cHandle->I2C_DR = ByteConverter::GetHigh(address);
		}
		if (addressSize >= 1) {
			if (WaitTxe() != ResultStatus::ok) {
				i2cHandle->I2C_CR1 |= (1 << 4); // STOP
				return ResultStatus::error;
			}
			i2cHandle->I2C_DR = ByteConverter::GetLow(address);
		}

		// Wait for BTF before RESTART (byte must finish transmitting)
		if (WaitBtf() != ResultStatus::ok) {
			i2cHandle->I2C_CR1 |= (1 << 4); // STOP
			return ResultStatus::error;
		}

		// Generate RESTART
		i2cHandle->I2C_CR1 |= (1 << 3); // START (repeated)
		if (WaitFlag(1 << 0) != ResultStatus::ok) { // STARTBIT
			return ResultStatus::error;
		}

		// Send device address + Read (bit 0 = 1)
		i2cHandle->I2C_DR = (device << 1) | 1U;
		if (WaitFlag(1 << 1) != ResultStatus::ok) { // ADDR
			i2cHandle->I2C_CR1 |= (1 << 4); // STOP
			return ResultStatus::error;
		}

		if (dataSize == 0) {
			// Clear ADDR, then STOP
			(void)i2cHandle->I2C_STS;
			i2cHandle->I2C_CR1 |= (1 << 4); // STOP
		} else if (dataSize == 1) {
			// NACK before clearing ADDR
			i2cHandle->I2C_CR1 &= ~(1 << 5); // Clear ACK
			(void)i2cHandle->I2C_STS;         // Clear ADDR
			i2cHandle->I2C_CR1 |= (1 << 4);   // STOP
		} else if (dataSize == 2) {
			// NACK, set POS-like behavior
			i2cHandle->I2C_CR1 &= ~(1 << 5); // Clear ACK
			(void)i2cHandle->I2C_STS;         // Clear ADDR
		} else {
			// ACK is already enabled
			(void)i2cHandle->I2C_STS; // Clear ADDR
		}

		// Read data bytes
		uint32 count = dataSize;
		while (count > 0) {
			if (count <= 3) {
				if (count == 1) {
					if (WaitRxne() != ResultStatus::ok) {
						return ResultStatus::error;
					}
					*readData = (uint8)i2cHandle->I2C_DR;
					readData++;
					count--;
				} else if (count == 2) {
					if (WaitBtf() != ResultStatus::ok) {
						return ResultStatus::error;
					}
					i2cHandle->I2C_CR1 |= (1 << 4); // STOP
					*readData = (uint8)i2cHandle->I2C_DR;
					readData++;
					count--;
					*readData = (uint8)i2cHandle->I2C_DR;
					readData++;
					count--;
				} else { // count == 3
					if (WaitBtf() != ResultStatus::ok) {
						return ResultStatus::error;
					}
					i2cHandle->I2C_CR1 &= ~(1 << 5); // Clear ACK
					*readData = (uint8)i2cHandle->I2C_DR;
					readData++;
					count--;
					if (WaitBtf() != ResultStatus::ok) {
						return ResultStatus::error;
					}
					i2cHandle->I2C_CR1 |= (1 << 4); // STOP
					*readData = (uint8)i2cHandle->I2C_DR;
					readData++;
					count--;
					*readData = (uint8)i2cHandle->I2C_DR;
					readData++;
					count--;
				}
			} else {
				if (WaitRxne() != ResultStatus::ok) {
					return ResultStatus::error;
				}
				*readData = (uint8)i2cHandle->I2C_DR;
				readData++;
				count--;

				// Double-read if BTF is set (guard: must not skip count==3 NACK path)
				if (count > 3 && (i2cHandle->I2C_STS & (1 << 2))) {
					*readData = (uint8)i2cHandle->I2C_DR;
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

		if (SlaveOwnsPort()) {
			return ResultStatus::busy;
		}

		// An error ends the transfer, so a new one may start. The F4 port does the same (STM32/F4/I2cAdapterF4.h:996), as do F1, G0, G4 and nRF52.
		if (state == ResultStatus::busy) {
			return ResultStatus::busy;
		}

		state = ResultStatus::busy;
		asyncDirection = AsyncDirection::Transmit;
		asyncPhase = AsyncPhase::Start;

		deviceAddress = device;
		registerAddress = address;
		registerAddressSize = addressSize;
		txDataPointer = writeData;
		txDataNeed = dataSize;
		txDataCounter = 0;
		asyncRegAddrBytesSent = 0;

		// Enable event and error interrupts
		i2cHandle->I2C_CR2 |= (1 << 7) | (1 << 6); // ITEVTEN | ITERREN
		i2cHandle->I2C_CR2 |= (1 << 8); // ITBUFEN

		// Generate START
		i2cHandle->I2C_CR1 |= (1 << 5); // ACK
		i2cHandle->I2C_CR1 |= (1 << 3); // START

		return ResultStatus::ok;
	}


	virtual ResultStatus ReadByteArrayAsync(uint8 device, uint16 address, uint8 addressSize, uint8 *readData, uint32 dataSize) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (SlaveOwnsPort()) {
			return ResultStatus::busy;
		}

		// An error ends the transfer, so a new one may start. The F4 port does the same (STM32/F4/I2cAdapterF4.h:996), as do F1, G0, G4 and nRF52.
		if (state == ResultStatus::busy) {
			return ResultStatus::busy;
		}

		state = ResultStatus::busy;
		asyncDirection = AsyncDirection::Receive;
		asyncPhase = AsyncPhase::Start;

		deviceAddress = device;
		registerAddress = address;
		registerAddressSize = addressSize;
		rxDataPointer = readData;
		rxDataNeed = dataSize;
		rxDataCounter = 0;
		asyncRegAddrBytesSent = 0;

		// Enable event and error interrupts
		i2cHandle->I2C_CR2 |= (1 << 7) | (1 << 6); // ITEVTEN | ITERREN
		i2cHandle->I2C_CR2 |= (1 << 8); // ITBUFEN

		// Generate START
		i2cHandle->I2C_CR1 |= (1 << 5); // ACK
		i2cHandle->I2C_CR1 |= (1 << 3); // START

		return ResultStatus::ok;
	}

};
