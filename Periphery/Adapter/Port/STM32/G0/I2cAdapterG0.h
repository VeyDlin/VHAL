#pragma once
#include <Adapter/I2cAdapter.h>
#include "stm32g0xx_ll_i2c.h"
#include <Utilities/Time/Ticks.h>
#include <Adapter/Port/STM32/G0/I2cTimingG0.h>


// Register-level driver of the I2C v2 peripheral of the STM32G0 (RM0444, the I2C section). The analog filter delay tAF of the
// part is the class constants AnalogFilterMinNs and AnalogFilterMaxNs, taken from the part datasheet:
//   AnalogFilterMinNs     the analog filter delay tAF, minimum, in nanoseconds
//   AnalogFilterMaxNs     the analog filter delay tAF, maximum, in nanoseconds
// The TIMINGR value is computed from the kernel clock the adapter is constructed with (I2cTimingG0.h). The part's LL header
// is included before this class: the LL names are not dependent, so they must be declared first.
//
// Master (blocking and asynchronous):
//   - Register addresses of 0, 1 or 2 bytes, sent high byte first. Any other size, a 7-bit device address above 0x7F, and a
//     transfer with neither register nor data are invalidParameter. A read of 0 bytes is invalidParameter.
//   - A read with a register address is a write of the register, then a repeated START, then the read.
//   - A transfer over 255 bytes uses RELOAD: the transfer continues in chunks of at most 255 bytes.
//   - A NACK of the address or of a data byte ends the transfer with a STOP. The blocking calls return error. The asynchronous
//     transfer reports AcknowledgeFailure through onError and ends in error, as the F4 port does.
//   - Arbitration loss ends the transfer without a STOP, and a bus error or an overrun ends it with a STOP. Both are reported
//     through onError on the asynchronous path.
//   - Every wait is bounded by the timeout of SetTimeout, measured with the system tick.
//   - CheckDeviceAsync and ScanAsync are notSupported.
//   - In slave mode every master call (the blocking and asynchronous calls, CheckDevice, Scan) returns busy and touches no
//     register.
//
// Slave behaviour:
//   - SetParameters returns busy while the listen is armed. StopSlaveListen on a port that is not listening touches nothing
//     and returns ok.
//   - 7-bit own address (Parameters::slaveAddress), clock stretching enabled by default.
//   - onSlaveAddressMatch(isRead) on every address match, before the first data byte.
//   - Callback order: a write is AddressMatch(false), Read(byte) for each byte, then Stop(false) and EndTransfer(). A read is
//     AddressMatch(true), Write() for each byte the master clocks, then Stop(true) and EndTransfer(). A repeated START gives
//     the next AddressMatch with no Stop before it.
//   - onSlaveRead(data) for every received byte (write transactions).
//   - onSlaveWrite() for every byte the master reads (TX), called once per byte.
//   - onSlaveStop(wasRead) and onSlaveEndTransfer() on every STOP condition.
//   - HoldSlave() inside onSlaveAddressMatch keeps SCL stretched after the callback: ADDR stays set and ADDRIE, TXIE and RXIE
//     are off, so no interrupt runs until ReleaseSlave. ReleaseSlave() turns ADDRIE back on, and the match is served again
//     through a second onSlaveAddressMatch. An error ends a hold. Holding needs clock stretching (SupportsSlaveHold() is
//     clockStretching). Stopping the listen ends a hold: PE is cleared and set again (see StopSlaveListen).
//   - onError(...) on bus error, arbitration loss and overrun. The listen state stays armed,
//     so the next transaction is served normally. onError ends the transfer: no Stop or EndTransfer follows for it (ruling 35).
//
// Timing: TIMINGR is computed from the kernel clock, the speed, the analog filter and the digital filter (I2cTimingG0.h,
// RM0444 section 32.4.5 and 32.4.9). SetParameters returns ResultStatus::notSupported for FastPlus, and when no TIMINGR value
// meets the bus limits for the clock and the filters.
// The STM32G0 I2C v2 port. The analog filter delay of the G0 is the tAF of its datasheet (STM32G071 datasheet, the tAF row of
// the I2C characteristics: 50 ns to 260 ns).
using AI2c = class I2cAdapterG0;


class I2cAdapterG0 : public I2cAdapter<I2C_TypeDef> {
private:
	static constexpr std::uint32_t AnalogFilterMinNs = 50;
	static constexpr std::uint32_t AnalogFilterMaxNs = 260;

	// The master phases of an asynchronous transfer. A write with a register address is one segment. A read with a register
	// address is a write segment of the register bytes, then a read segment that starts with a repeated START.
	enum class MasterPhase {
		Write,
		Read
	};

	// What a blocking or asynchronous step waits for on the bus.
	enum class MasterWait {
		Txis,
		Rxne,
		Tc,
		Tcr,
		Stop,
		BusFree
	};

	// How a blocking wait ended.
	enum class MasterOutcome {
		Done,
		Nack,
		BusError,
		Arbitration,
		Timeout
	};


	static constexpr uint32 MaxChunkBytes = 255;
	static constexpr uint8 MaxDeviceAddress = 0x7F;
	// The PE read-back of StopSlaveListen gives up after this many reads, when PE still reads set.
	static constexpr uint8 MaxPeReadBacks = 8;

	bool slaveTransferIsRead = false;
	// HoldSlave was called in the address match callback, and the bus stays stretched until ReleaseSlave clears it. The flag is
	// set in the interrupt and cleared from a thread (ReleaseSlave, StopSlaveListen), so it is volatile and each clear runs in a
	// critical section.
	volatile bool slaveHoldRequested = false;
	// True only while onSlaveAddressMatch runs: the one place where HoldSlave is valid. The interrupt sets and clears it, and
	// StopSlaveListen clears it too.
	volatile bool slaveInAddressMatch = false;
	// True from StartSlaveListen to StopSlaveListen. The interrupt reads it, and SetParameters and the master calls read it too. A
	// hold and a replay exist only while the listen is armed, so this flag covers them.
	volatile bool slaveListening = false;
	// StopSlaveListen ran inside onSlaveAddressMatch. The match step then enables nothing.
	volatile bool slaveListenStoppedInCallback = false;
	// A slave transfer is open from its address match until its Stop or an error ends it (ruling 35). A STOPF with no open transfer
	// reports nothing. The interrupt and StopSlaveListen both change it.
	volatile bool slaveTransferOpen = false;
	MasterPhase masterPhase = MasterPhase::Write;
	bool masterIsRead = false;
	// A NACK was seen in an asynchronous transfer. The error is reported at the STOP that the controller sends after it.
	bool nackPending = false;
	uint8 registerBytesSent = 0;
	uint32 masterBytesLeft = 0;



public:
	I2cAdapterG0() { }
	I2cAdapterG0(I2C_TypeDef *i2c, uint32 busClockHz):I2cAdapter(i2c, busClockHz) { }



	virtual void IrqEventHandler() override {
		if(parameters.mode == Mode::Master) {
			MasterIrqEvent();
		} else {
			SlaveIrqEvent();
		}
	}



	virtual void IrqErrorHandler() override {
		if(!LL_I2C_IsEnabledIT_ERR(i2cHandle)) {
			return;
		}

		if(parameters.mode == Mode::Master) {
			MasterErrorHandler();
			return;
		}

		if(LL_I2C_IsActiveFlag_BERR(i2cHandle)) {
			LL_I2C_ClearFlag_BERR(i2cHandle);
			SlaveAbortTransfer();
			CallError(Error::MisplacedStartStop);
		}

		if(LL_I2C_IsActiveFlag_ARLO(i2cHandle)) {
			LL_I2C_ClearFlag_ARLO(i2cHandle);
			SlaveAbortTransfer();
			CallError(Error::ArbitrationLost);
		}

		if(LL_I2C_IsActiveFlag_OVR(i2cHandle)) {
			LL_I2C_ClearFlag_OVR(i2cHandle);
			SlaveAbortTransfer();
			CallError(Error::OverUnderRun);
		}
	}



	// Single entry point for both I2C1_EV and I2C1_ER interrupt vectors.
	inline void IrqHandler() {
		if(i2cHandle->ISR & (I2C_ISR_BERR | I2C_ISR_ARLO | I2C_ISR_OVR)) {
			IrqErrorHandler();
		} else {
			IrqEventHandler();
		}
	}



	// The clock and the pins are set up only while the bus is idle, so a transfer keeps the settings it started with. A slave listen
	// (with any hold or replay in it) keeps the settings too: the port is refused with busy until the listen stops.
	virtual ResultStatus SetParameters(Parameters val) override {
		System::CriticalSection(true);
		bool listening = slaveListening;
		System::CriticalSection(false);

		if(state == ResultStatus::busy || listening) {
			return ResultStatus::busy;
		}

		parameters = val;
		ResultStatus status = Initialization();
		if(status == ResultStatus::ok) {
			peripheryState = PeripheryState::initialized;
		}

		return status;
	}



	// Turns the instance off. The slave listen and the master transfer in flight end, and their interrupts are disabled, before
	// LL_I2C_DeInit resets this instance alone through its own RCC reset bit. The SCL and SDA pins and the NVIC line are left to
	// the BSP's afterPeripheryDeinitialization.
	virtual ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		StopSlaveListen();
		EndTransfer(ResultStatus::ready);

		if(LL_I2C_DeInit(i2cHandle) != ErrorStatus::SUCCESS) {
			return ResultStatus::error;
		}

		ResetTransferState();
		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}



	~I2cAdapterG0() {
		if(peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}



	// The listen flag is set before the interrupt enables go on, so an interrupt that runs at once sees a listen.
	virtual ResultStatus StartSlaveListen() override {
		System::CriticalSection(true);
		slaveListening = true;
		System::CriticalSection(false);

		LL_I2C_EnableOwnAddress1(i2cHandle);
		LL_I2C_EnableIT_ADDR(i2cHandle);
		LL_I2C_EnableIT_NACK(i2cHandle);
		LL_I2C_EnableIT_ERR(i2cHandle);
		LL_I2C_EnableIT_STOP(i2cHandle);
		return ResultStatus::ok;
	}



	// Turns the listen off. A port that is not listening has nothing to stop and is left alone. The interrupt enables go off in the
	// same critical section as the flags, so the interrupt cannot run between them. A stop inside onSlaveAddressMatch is recorded for
	// the match step, which then enables nothing.
	virtual ResultStatus StopSlaveListen() override {
		if(!slaveListening) {
			return ResultStatus::ok;
		}

		System::CriticalSection(true);
		LL_I2C_DisableOwnAddress1(i2cHandle);
		LL_I2C_DisableIT_ADDR(i2cHandle);
		LL_I2C_DisableIT_NACK(i2cHandle);
		LL_I2C_DisableIT_ERR(i2cHandle);
		LL_I2C_DisableIT_STOP(i2cHandle);
		LL_I2C_DisableIT_TX(i2cHandle);
		LL_I2C_DisableIT_RX(i2cHandle);

		// The flags are read and cleared in this critical section, because the interrupt reads them. A transfer this cuts closes
		// without a Stop or an EndTransfer.
		slaveListenStoppedInCallback = slaveInAddressMatch;
		slaveHoldRequested = false;
		slaveInAddressMatch = false;
		slaveListening = false;
		slaveTransferOpen = false;
		System::CriticalSection(false);

		// In slave mode every stop resets PE, held or not. Master calls are refused in slave mode (ruling 37), so no master transfer
		// runs here. PE = 0 releases SCL and SDA, clears the pending STOPF and RXNE, and resets the status bits (LL_I2C_Disable note,
		// stm32g0xx_ll_i2c.h:438), so an RXDR not yet read cannot keep SCL stretched and the master cannot clock on into a slave that
		// no longer services RXNE. The reset is this adapter's own sequence, not ST's: clear PE, read it back until it reads 0, then
		// set PE. STM32Cube's LL_I2C_Init has no read-back; it is a Disable, a set and an Enable (stm32g0xx_ll_i2c.c:150, :166-167).
		// A read of 0 shows that the bit has cleared; the 3-cycle minimum is not measured. On the chip one read is expected to be
		// enough; the bound only stops a broken peripheral from hanging the call.
		if(SlaveOwnsPort()) {
			LL_I2C_Disable(i2cHandle);

			bool peCleared = false;
			uint8 readBacks = 0;
			while(!peCleared && readBacks < MaxPeReadBacks) {
				readBacks++;
				peCleared = !LL_I2C_IsEnabled(i2cHandle);
			}

			if(!peCleared) {
				return ResultStatus::error;
			}
			LL_I2C_Enable(i2cHandle);
		}
		return ResultStatus::ok;
	}



	// The hold needs clock stretching: without it the bus would run on while the callback decides.
	virtual bool SupportsSlaveHold() const override {
		return parameters.clockStretching;
	}



	// A port with no hold (clock stretching off) returns notSupported inside the callback and outside it.
	virtual ResultStatus HoldSlave() override {
		if(!SupportsSlaveHold()) {
			return ResultStatus::notSupported;
		}

		if(!slaveInAddressMatch) {
			return ResultStatus::busy;
		}

		slaveHoldRequested = true;
		return ResultStatus::ok;
	}



	virtual ResultStatus ReleaseSlave() override {
		// Runs from a thread while the interrupt may read the flag, so the read, the clear and the re-arm are one critical section.
		// ADDR is still set, so the enabled interrupt fires at once and runs the address-match step again.
		System::CriticalSection(true);
		if(slaveHoldRequested) {
			slaveHoldRequested = false;
			LL_I2C_EnableIT_ADDR(i2cHandle);
		}
		System::CriticalSection(false);
		return ResultStatus::ok;
	}



	// Probes the device with a START, the address and a STOP, and no data. The call is repeated up to repeat times, and at least once.
	virtual ResultStatus CheckDevice(uint8 deviceAddress, uint16 repeat) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if(deviceAddress > MaxDeviceAddress) {
			return ResultStatus::invalidParameter;
		}

		ResultStatus status = ResultStatus::ok;
		uint16 attempts = 0;
		do {
			status = CheckDeviceOnce(deviceAddress);
			attempts++;
		} while(status == ResultStatus::error && attempts < repeat);

		return status;
	}



	virtual ResultStatus CheckDeviceAsync(uint8, uint16) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if(SlaveOwnsPort()) {
			return ResultStatus::busy;
		}

		return ResultStatus::notSupported;
	}



	// Probes the addresses 0x08 to 0x77. The other addresses are reserved by the I2C specification (UM10204). The scan stops
	// when the list is full.
	virtual Result<uint8> Scan(uint8 *listBuffer, uint8 size) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if(SlaveOwnsPort()) {
			return ResultStatus::busy;
		}

		uint8 count = 0;

		for(uint8 address = 0x08; address <= 0x77 && count < size; address++) {
			if(CheckDevice(address, 1) == ResultStatus::ok) {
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

		if(SlaveOwnsPort()) {
			return ResultStatus::busy;
		}

		return { ResultStatus::notSupported };
	}



	virtual ResultStatus WriteByteArray(uint8 device, uint16 address, uint8 addressSize, uint8 *writeData, uint32 dataSize) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if(!ValidTransfer(device, addressSize, dataSize, false)) {
			return ResultStatus::invalidParameter;
		}

		return WriteBlocking(device, address, addressSize, writeData, dataSize);
	}



	virtual ResultStatus ReadByteArray(uint8 device, uint16 address, uint8 addressSize, uint8 *readData, uint32 dataSize) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if(!ValidTransfer(device, addressSize, dataSize, true)) {
			return ResultStatus::invalidParameter;
		}

		return ReadBlocking(device, address, addressSize, readData, dataSize);
	}



	virtual ResultStatus WriteByteArrayAsync(uint8 device, uint16 address, uint8 addressSize, uint8 *writeData, uint32 dataSize) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if(!ValidTransfer(device, addressSize, dataSize, false)) {
			return ResultStatus::invalidParameter;
		}

		return StartMasterAsync(device, address, addressSize, writeData, dataSize, false);
	}



	virtual ResultStatus ReadByteArrayAsync(uint8 device, uint16 address, uint8 addressSize, uint8 *readData, uint32 dataSize) override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if(!ValidTransfer(device, addressSize, dataSize, true)) {
			return ResultStatus::invalidParameter;
		}

		return StartMasterAsync(device, address, addressSize, readData, dataSize, true);
	}



protected:
	virtual ResultStatus Initialization() override {
		// The arguments are checked before the user's pre-initialisation hook runs, since nothing is set up for them.
		if(parameters.digitalFilter > I2cTimingG0::MaxDigitalFilter) {
			return ResultStatus::invalidParameter;
		}

		uint32 timing = 0;
		uint32 speedHz = static_cast<uint32>(parameters.speed) * 1000U;
		if(!I2cTimingG0::Compute(inputBusClockHz, speedHz, parameters.analogFilter, AnalogFilterMinNs, AnalogFilterMaxNs, parameters.digitalFilter, timing)) {
			return ResultStatus::notSupported;
		}

		ResultStatus status = BeforeInitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		// LL_I2C_Init writes OAR1 as a raw register value: the 7-bit address goes to bits 7:1.
		LL_I2C_InitTypeDef init = {
			.PeripheralMode = LL_I2C_MODE_I2C,
			.Timing = timing,
			.AnalogFilter = parameters.analogFilter ? LL_I2C_ANALOGFILTER_ENABLE : LL_I2C_ANALOGFILTER_DISABLE,
			.DigitalFilter = parameters.digitalFilter,
			.OwnAddress1 = static_cast<uint32>(parameters.slaveAddress) << 1,
			.TypeAcknowledge = LL_I2C_ACK,
			.OwnAddrSize = LL_I2C_OWNADDRESS1_7BIT
		};

		if(LL_I2C_Init(i2cHandle, &init) != SUCCESS) {
			return ResultStatus::error;
		}

		LL_I2C_EnableAutoEndMode(i2cHandle);

		LL_I2C_SetOwnAddress2(i2cHandle, 0, LL_I2C_OWNADDRESS2_NOMASK);
		LL_I2C_DisableOwnAddress2(i2cHandle);
		LL_I2C_DisableGeneralCall(i2cHandle);

		if(parameters.clockStretching) {
			LL_I2C_EnableClockStretching(i2cHandle);
		} else {
			LL_I2C_DisableClockStretching(i2cHandle);
		}

		return AfterInitialization();
	}



private:
	static bool ValidTransfer(uint8 device, uint8 addressSize, uint32 dataSize, bool isRead) {
		if(device > MaxDeviceAddress || addressSize > 2) {
			return false;
		}

		if(isRead) {
			return dataSize > 0;
		}

		return addressSize > 0 || dataSize > 0;
	}



	static uint8 RegisterByte(uint16 address, uint8 addressSize, uint32 index) {
		uint32 shift = 8U * (addressSize - 1U - index);
		return static_cast<uint8>((static_cast<uint32>(address) >> shift) & 0xFFU);
	}



	inline void SlaveIrqEvent() {
		// A stopped listen runs nothing. A hold enables no event source, so an entry here during a hold is stray: ADDR stays set until
		// ReleaseSlave, and nothing runs the address match a second time.
		if(!slaveListening || slaveHoldRequested) {
			return;
		}

		if(LL_I2C_IsActiveFlag_ADDR(i2cHandle)) {
			SlaveAddressMatch();
			return;
		}

		if(LL_I2C_IsActiveFlag_TXIS(i2cHandle)) {
			uint8 data = CallSlaveWrite();
			LL_I2C_TransmitData8(i2cHandle, data);
			return;
		}

		if(LL_I2C_IsActiveFlag_RXNE(i2cHandle)) {
			uint8 data = LL_I2C_ReceiveData8(i2cHandle);
			CallSlaveRead(data);
			return;
		}

		if(LL_I2C_IsActiveFlag_NACK(i2cHandle)) {
			// Normal end of a master read: the master NACKs the last byte.
			LL_I2C_ClearFlag_NACK(i2cHandle);
			return;
		}

		if(LL_I2C_IsActiveFlag_STOP(i2cHandle)) {
			SlaveStop();
			return;
		}
	}



	inline void SlaveAddressMatch() {
		// LL_I2C_GetAddressMatchCode returns the matched address shifted left by one (R/W bit excluded).
		uint32 matchCode = LL_I2C_GetAddressMatchCode(i2cHandle) >> 1;
		if(matchCode != parameters.slaveAddress) {
			LL_I2C_ClearFlag_ADDR(i2cHandle);
			CallError(Error::SlaveAddressMatch);
			return;
		}

		slaveTransferIsRead = (LL_I2C_GetTransferDirection(i2cHandle) == LL_I2C_DIRECTION_READ);
		slaveTransferOpen = true;

		// The callback runs before the transfer's interrupts are enabled, so the application resets its TX index before the first TXIS.
		slaveInAddressMatch = true;
		CallSlaveAddressMatch(slaveTransferIsRead);
		slaveInAddressMatch = false;

		// A stop inside the callback already reset PE (StopSlaveListen), which clears ADDR. Nothing is enabled here.
		if(slaveListenStoppedInCallback) {
			slaveListenStoppedInCallback = false;
			return;
		}

		// A held match keeps ADDR set and enables no event source: ADDRIE, TXIE and RXIE are off, so the bus stays stretched and no
		// interrupt runs until ReleaseSlave. A pending TXIS with ADDR set would otherwise fire again and again.
		if(slaveHoldRequested) {
			LL_I2C_DisableIT_ADDR(i2cHandle);
			LL_I2C_DisableIT_TX(i2cHandle);
			LL_I2C_DisableIT_RX(i2cHandle);
			return;
		}

		if(slaveTransferIsRead) {
			LL_I2C_DisableIT_RX(i2cHandle);
			LL_I2C_EnableIT_TX(i2cHandle);
		} else {
			LL_I2C_DisableIT_TX(i2cHandle);
			LL_I2C_EnableIT_RX(i2cHandle);
		}

		LL_I2C_ClearFlag_ADDR(i2cHandle);
	}



	inline void SlaveStop() {
		LL_I2C_DisableIT_TX(i2cHandle);
		LL_I2C_DisableIT_RX(i2cHandle);
		// Drops a byte preloaded into TXDR that the master did not clock out.
		LL_I2C_ClearFlag_TXE(i2cHandle);
		LL_I2C_ClearFlag_STOP(i2cHandle);

		// A STOP with no open transfer is the STOP of a transfer an error already ended (ruling 35): it reports nothing.
		if(!slaveTransferOpen) {
			return;
		}

		slaveTransferOpen = false;
		CallSlaveStop(slaveTransferIsRead);
		CallSlaveEndTransfer();
	}



	inline void SlaveAbortTransfer() {
		LL_I2C_DisableIT_TX(i2cHandle);
		LL_I2C_DisableIT_RX(i2cHandle);
		LL_I2C_ClearFlag_TXE(i2cHandle);
		// The error ends the transfer: its Stop and EndTransfer are not reported (ruling 35).
		slaveTransferOpen = false;
		slaveTransferIsRead = false;

		// An error ends a hold: the bus is no longer the held transfer's, so the match interrupt is armed for the next match. This
		// runs in the interrupt, which excludes ReleaseSlave's critical section on one core, so it needs none.
		if(slaveHoldRequested) {
			slaveHoldRequested = false;
			slaveInAddressMatch = false;
			// The held match is dropped: ADDR is still set from it, and clearing it here keeps the re-armed ADDRIE from firing at once
			// and running the address match again for the aborted transfer.
			LL_I2C_ClearFlag_ADDR(i2cHandle);
			LL_I2C_EnableIT_ADDR(i2cHandle);
		}
	}



	// ---- Master, blocking -------------------------------------------------------------------------------------------------------



	ResultStatus CheckDeviceOnce(uint8 device) {
		if(PrepareBlocking() != ResultStatus::ok) {
			return ResultStatus::busy;
		}

		StartChunk(device, false, 0, false, true);

		MasterOutcome outcome = WaitMaster(MasterWait::Stop);
		if(outcome == MasterOutcome::Done) {
			LL_I2C_ClearFlag_STOP(i2cHandle);
			return ResultStatus::ok;
		}

		return FailTransfer(outcome);
	}



	ResultStatus WriteBlocking(uint8 device, uint16 address, uint8 addressSize, uint8 *data, uint32 size) {
		ResultStatus status = PrepareBlocking();
		if(status != ResultStatus::ok) {
			return status;
		}

		uint32 total = addressSize + size;
		StartChunk(device, false, total, false, true);
		uint32 chunkLeft = total > MaxChunkBytes ? MaxChunkBytes : total;

		for(uint32 i = 0; i < total; i++) {
			if(chunkLeft == 0) {
				MasterOutcome outcome = WaitMaster(MasterWait::Tcr);
				if(outcome != MasterOutcome::Done) {
					return FailTransfer(outcome);
				}
				chunkLeft = total - i > MaxChunkBytes ? MaxChunkBytes : total - i;
				StartChunk(device, false, total - i, false, false);
			}

			uint8 value = i < addressSize ? RegisterByte(address, addressSize, i) : data[i - addressSize];

			MasterOutcome outcome = WaitMaster(MasterWait::Txis);
			if(outcome != MasterOutcome::Done) {
				return FailTransfer(outcome);
			}
			LL_I2C_TransmitData8(i2cHandle, value);
			chunkLeft--;
		}

		MasterOutcome outcome = WaitMaster(MasterWait::Stop);
		if(outcome != MasterOutcome::Done) {
			return FailTransfer(outcome);
		}
		LL_I2C_ClearFlag_STOP(i2cHandle);
		return ResultStatus::ok;
	}



	ResultStatus ReadBlocking(uint8 device, uint16 address, uint8 addressSize, uint8 *data, uint32 size) {
		ResultStatus status = PrepareBlocking();
		if(status != ResultStatus::ok) {
			return status;
		}

		if(addressSize > 0) {
			// The register address goes out in a write segment that ends in software, so the read can repeat the START.
			StartChunk(device, false, addressSize, true, true);
			for(uint8 i = 0; i < addressSize; i++) {
				MasterOutcome outcome = WaitMaster(MasterWait::Txis);
				if(outcome != MasterOutcome::Done) {
					return FailTransfer(outcome);
				}
				LL_I2C_TransmitData8(i2cHandle, RegisterByte(address, addressSize, i));
			}

			MasterOutcome outcome = WaitMaster(MasterWait::Tc);
			if(outcome != MasterOutcome::Done) {
				return FailTransfer(outcome);
			}
		}

		StartChunk(device, true, size, false, true);
		uint32 chunkLeft = size > MaxChunkBytes ? MaxChunkBytes : size;

		for(uint32 i = 0; i < size; i++) {
			if(chunkLeft == 0) {
				MasterOutcome outcome = WaitMaster(MasterWait::Tcr);
				if(outcome != MasterOutcome::Done) {
					return FailTransfer(outcome);
				}
				chunkLeft = size - i > MaxChunkBytes ? MaxChunkBytes : size - i;
				StartChunk(device, true, size - i, false, false);
			}

			MasterOutcome outcome = WaitMaster(MasterWait::Rxne);
			if(outcome != MasterOutcome::Done) {
				return FailTransfer(outcome);
			}
			data[i] = LL_I2C_ReceiveData8(i2cHandle);
			chunkLeft--;
		}

		MasterOutcome outcome = WaitMaster(MasterWait::Stop);
		if(outcome != MasterOutcome::Done) {
			return FailTransfer(outcome);
		}
		LL_I2C_ClearFlag_STOP(i2cHandle);
		return ResultStatus::ok;
	}



	// A port in slave mode is not a master: its interrupts serve the slave, so every master start is refused with busy.
	bool SlaveOwnsPort() const {
		return parameters.mode == Mode::Slave;
	}



	// Waits for the bus to be free and turns the peripheral on. A transfer that is still running asynchronously is busy.
	ResultStatus PrepareBlocking() {
		if(state == ResultStatus::busy || SlaveOwnsPort()) {
			return ResultStatus::busy;
		}

		uint64 tickStart = System::GetMs();
		while(LL_I2C_IsActiveFlag_BUSY(i2cHandle)) {
			if(Ticks::Exceeded(System::GetMs(), tickStart, static_cast<uint64>(timeout))) {
				return ResultStatus::busy;
			}
		}

		if(!LL_I2C_IsEnabled(i2cHandle)) {
			LL_I2C_Enable(i2cHandle);
		}
		return ResultStatus::ok;
	}



	// Writes CR2 for one chunk of a segment. The chunk holds at most 255 bytes. A longer segment sets RELOAD, and the last chunk
	// ends with AUTOEND. A software-ended segment ends with TC instead, so the caller can repeat the START.
	void StartChunk(uint8 device, bool isRead, uint32 remaining, bool softwareEnd, bool start) {
		uint32 bytes = remaining > MaxChunkBytes ? MaxChunkBytes : remaining;
		uint32 value = (static_cast<uint32>(device) << 1) | (bytes << I2C_CR2_NBYTES_Pos);

		if(isRead) {
			value |= I2C_CR2_RD_WRN;
		}

		if(remaining > MaxChunkBytes) {
			value |= I2C_CR2_RELOAD;
		} else if(!softwareEnd) {
			value |= I2C_CR2_AUTOEND;
		}

		if(start) {
			value |= I2C_CR2_START;
		}

		i2cHandle->CR2 = value;
	}



	// Waits for one bus event, bounded by the timeout. A NACK, an arbitration loss or a bus error ends the wait early. The
	// flags are read through the LL functions, as the F4 port reads them, so a simulated peripheral sees each poll.
	MasterOutcome WaitMaster(MasterWait wait) {
		uint64 tickStart = System::GetMs();
		while(true) {
			if(LL_I2C_IsActiveFlag_NACK(i2cHandle)) {
				return MasterOutcome::Nack;
			}

			if(LL_I2C_IsActiveFlag_ARLO(i2cHandle)) {
				return MasterOutcome::Arbitration;
			}

			if(LL_I2C_IsActiveFlag_BERR(i2cHandle) || LL_I2C_IsActiveFlag_OVR(i2cHandle)) {
				return MasterOutcome::BusError;
			}

			if(MasterEventSet(wait)) {
				return MasterOutcome::Done;
			}

			if(Ticks::Exceeded(System::GetMs(), tickStart, static_cast<uint64>(timeout))) {
				return MasterOutcome::Timeout;
			}
		}
	}



	bool MasterEventSet(MasterWait wait) {
		switch(wait) {
			case MasterWait::Txis:
				return LL_I2C_IsActiveFlag_TXIS(i2cHandle) != 0;
			case MasterWait::Rxne:
				return LL_I2C_IsActiveFlag_RXNE(i2cHandle) != 0;
			case MasterWait::Tc:
				return LL_I2C_IsActiveFlag_TC(i2cHandle) != 0;
			case MasterWait::Tcr:
				return LL_I2C_IsActiveFlag_TCR(i2cHandle) != 0;
			case MasterWait::Stop:
				return LL_I2C_IsActiveFlag_STOP(i2cHandle) != 0;
			case MasterWait::BusFree:
				return LL_I2C_IsActiveFlag_BUSY(i2cHandle) == 0;
		}
		return false;
	}



	// Ends a blocking transfer that failed, as the reference driver ends it (STM32 HAL, I2C_IsErrorOccurred). A NACK is followed by the
	// controller's own STOP: the adapter waits for it and writes no STOP. A bus error or an overrun clears its flag, and an
	// arbitration loss releases the bus by itself; no STOP is written for any of them. Every failure flushes the transmit data and
	// clears the address and count fields of CR2. A timeout returns without any of that, as the F4 port does.
	ResultStatus FailTransfer(MasterOutcome outcome) {
		switch(outcome) {
			case MasterOutcome::Done:
				return ResultStatus::ok;
			case MasterOutcome::Timeout:
				return ResultStatus::timeout;
			case MasterOutcome::Arbitration:
				LL_I2C_ClearFlag_ARLO(i2cHandle);
				break;
			case MasterOutcome::Nack:
				LL_I2C_ClearFlag_NACK(i2cHandle);
				WaitAutomaticStop();
				break;
			case MasterOutcome::BusError:
				LL_I2C_ClearFlag_BERR(i2cHandle);
				LL_I2C_ClearFlag_OVR(i2cHandle);
				break;
		}

		FlushTransmitData();
		ClearAddressAndCount();
		return ResultStatus::error;
	}



	// Waits for the STOP that the controller sends by itself after a NACK, bounded by the timeout, and clears its flag. As the
	// reference driver does, a STOP that does not come is requested once with CR2.STOP while the bus is busy, and the wait runs
	// again. When it still does not come, the wait gives up and the flag stays set.
	void WaitAutomaticStop() {
		uint64 tickStart = System::GetMs();
		bool requested = false;
		while(!LL_I2C_IsActiveFlag_STOP(i2cHandle)) {
			if(Ticks::Exceeded(System::GetMs(), tickStart, static_cast<uint64>(timeout))) {
				if(requested || !LL_I2C_IsActiveFlag_BUSY(i2cHandle)) {
					return;
				}
				LL_I2C_GenerateStopCondition(i2cHandle);
				requested = true;
				tickStart = System::GetMs();
			}
		}
		LL_I2C_ClearFlag_STOP(i2cHandle);
	}



	// A transmit data interrupt that is still pending gets a dummy byte, and TXDR is flushed when it holds a byte (the reference
	// driver does both).
	void FlushTransmitData() {
		if(LL_I2C_IsActiveFlag_TXIS(i2cHandle)) {
			LL_I2C_TransmitData8(i2cHandle, 0);
		}
		if(!LL_I2C_IsActiveFlag_TXE(i2cHandle)) {
			LL_I2C_ClearFlag_TXE(i2cHandle);
		}
	}



	// Clears the slave address, the byte count, RELOAD and the direction of CR2, as the reference driver does after a failure. The
	// STOP, START and AUTOEND bits are left alone.
	void ClearAddressAndCount() {
		i2cHandle->CR2 = i2cHandle->CR2 & ~(I2C_CR2_SADD | I2C_CR2_NBYTES | I2C_CR2_RELOAD | I2C_CR2_RD_WRN);
	}



	// ---- Master, asynchronous ---------------------------------------------------------------------------------------------------



	ResultStatus StartMasterAsync(uint8 device, uint16 address, uint8 addressSize, uint8 *buffer, uint32 size, bool isRead) {
		if(state == ResultStatus::busy || SlaveOwnsPort()) {
			return ResultStatus::busy;
		}

		state = ResultStatus::busy;
		deviceAddress = device;
		registerAddress = address;
		registerAddressSize = addressSize;
		registerBytesSent = 0;
		masterIsRead = isRead;
		nackPending = false;

		txDataNeed = 0;
		txDataCounter = 0;
		txDataPointer = nullptr;
		rxDataNeed = 0;
		rxDataCounter = 0;
		rxDataPointer = nullptr;

		if(isRead) {
			rxDataNeed = size;
			rxDataPointer = buffer;
		} else {
			txDataNeed = size;
			txDataPointer = buffer;
		}

		if(!isRead) {
			masterPhase = MasterPhase::Write;
			masterBytesLeft = addressSize + size;
		} else if(addressSize > 0) {
			masterPhase = MasterPhase::Write;
			masterBytesLeft = addressSize;
		} else {
			masterPhase = MasterPhase::Read;
			masterBytesLeft = size;
		}

		if(!LL_I2C_IsEnabled(i2cHandle)) {
			LL_I2C_Enable(i2cHandle);
		}

		LL_I2C_EnableIT_TX(i2cHandle);
		LL_I2C_EnableIT_RX(i2cHandle);
		LL_I2C_EnableIT_TC(i2cHandle);
		LL_I2C_EnableIT_STOP(i2cHandle);
		LL_I2C_EnableIT_NACK(i2cHandle);
		LL_I2C_EnableIT_ERR(i2cHandle);

		if(masterPhase == MasterPhase::Write) {
			// A read with a register ends its write segment in software, so the TC event starts the read.
			StartChunk(device, false, masterBytesLeft, isRead, true);
		} else {
			StartChunk(device, true, masterBytesLeft, false, true);
		}

		return ResultStatus::ok;
	}



	void MasterIrqEvent() {
		if(LL_I2C_IsActiveFlag_NACK(i2cHandle)) {
			// The controller sends the STOP by itself: the error is reported at that STOP, when the flag is cleared.
			LL_I2C_ClearFlag_NACK(i2cHandle);
			nackPending = true;
			return;
		}

		if(LL_I2C_IsActiveFlag_STOP(i2cHandle)) {
			LL_I2C_ClearFlag_STOP(i2cHandle);
			if(nackPending) {
				nackPending = false;
				FlushTransmitData();
				ClearAddressAndCount();
				EndTransfer(ResultStatus::error);
				CallError(Error::AcknowledgeFailure);
				return;
			}
			bool segmentsDone = masterBytesLeft == 0 && !(masterPhase == MasterPhase::Write && masterIsRead);
			if(segmentsDone) {
				CompleteTransfer();
			} else {
				EndTransfer(ResultStatus::error);
				CallError(Error::MisplacedStartStop);
			}
			return;
		}

		if(LL_I2C_IsActiveFlag_TCR(i2cHandle)) {
			StartChunk(static_cast<uint8>(deviceAddress), masterPhase == MasterPhase::Read, masterBytesLeft, false, false);
			return;
		}

		if(LL_I2C_IsActiveFlag_TC(i2cHandle)) {
			// The register address is sent: the repeated START starts the read segment.
			masterPhase = MasterPhase::Read;
			masterBytesLeft = rxDataNeed;
			StartChunk(static_cast<uint8>(deviceAddress), true, masterBytesLeft, false, true);
			return;
		}

		if(LL_I2C_IsActiveFlag_TXIS(i2cHandle)) {
			if(masterPhase == MasterPhase::Write && masterBytesLeft > 0) {
				LL_I2C_TransmitData8(i2cHandle, NextWriteByte());
				masterBytesLeft--;
			}
			return;
		}

		if(LL_I2C_IsActiveFlag_RXNE(i2cHandle)) {
			if(masterPhase == MasterPhase::Read && masterBytesLeft > 0) {
				*rxDataPointer = LL_I2C_ReceiveData8(i2cHandle);
				rxDataPointer++;
				rxDataCounter++;
				masterBytesLeft--;
			}
			return;
		}
	}



	uint8 NextWriteByte() {
		if(registerBytesSent < registerAddressSize) {
			uint8 value = RegisterByte(registerAddress, registerAddressSize, registerBytesSent);
			registerBytesSent++;
			return value;
		}

		uint8 value = *txDataPointer;
		txDataPointer++;
		txDataCounter++;
		return value;
	}



	void MasterErrorHandler() {
		Error found[3] = { Error::None, Error::None, Error::None };
		uint8 count = 0;

		if(LL_I2C_IsActiveFlag_BERR(i2cHandle)) {
			LL_I2C_ClearFlag_BERR(i2cHandle);
			found[count++] = Error::MisplacedStartStop;
		}

		if(LL_I2C_IsActiveFlag_ARLO(i2cHandle)) {
			LL_I2C_ClearFlag_ARLO(i2cHandle);
			found[count++] = Error::ArbitrationLost;
		}

		if(LL_I2C_IsActiveFlag_OVR(i2cHandle)) {
			LL_I2C_ClearFlag_OVR(i2cHandle);
			found[count++] = Error::OverUnderRun;
		}

		if(count == 0) {
			return;
		}

		// As the reference driver, no STOP is written: the bus error, the overrun and the arbitration loss end the transfer, which
		// flushes the transmit data and clears the address and count fields.
		FlushTransmitData();
		ClearAddressAndCount();
		EndTransfer(ResultStatus::error);

		for(uint8 i = 0; i < count; i++) {
			CallError(found[i]);
		}
	}



	void CompleteTransfer() {
		EndTransfer(ResultStatus::ready);

		if(onComplete != nullptr) {
			onComplete();
		}
	}



	// Turns the master interrupts off and sets the state the transfer ends in: ready, or error after a failed bus event.
	void EndTransfer(ResultStatus endState) {
		LL_I2C_DisableIT_TX(i2cHandle);
		LL_I2C_DisableIT_RX(i2cHandle);
		LL_I2C_DisableIT_TC(i2cHandle);
		LL_I2C_DisableIT_STOP(i2cHandle);
		LL_I2C_DisableIT_NACK(i2cHandle);
		LL_I2C_DisableIT_ERR(i2cHandle);

		state = endState;
	}



	// Sets the transfer fields back to the values of a fresh adapter. The parameters, the timeout and the callbacks are kept.
	void ResetTransferState() {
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
		slaveHoldRequested = false;
		slaveInAddressMatch = false;
		slaveListening = false;
		slaveListenStoppedInCallback = false;
		slaveTransferOpen = false;
		masterPhase = MasterPhase::Write;
		masterIsRead = false;
		nackPending = false;
		registerBytesSent = 0;
		masterBytesLeft = 0;
	}
};
