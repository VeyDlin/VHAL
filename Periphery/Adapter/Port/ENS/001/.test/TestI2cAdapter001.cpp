#include <VHAL.h>
#include <Ens001Sim.h>
#include <VhalCheck.h>
#include <Adapter/Port/ENS/001/I2cAdapter001.h>
#include <string>


namespace {


void ResetRegisters() {
	SimResetI2cBlock(simI2c0);
	SimResetI2cBlock(simI2c1);
	simSyscon = {};
	simAddressClearCount = 0;
}


// Exposes the parameters the block has stored, and the state of its transfer.
class I2cProbe : public I2cAdapter001 {
public:
	using I2cAdapter001::I2cAdapter001;

	Mode StoredMode() const {
		return parameters.mode;
	}

	ResultStatus State() const {
		return state;
	}
};


// Status word bits (RM ENS001 p.124-125) and control bits (p.121-123), as the tests set and read them.
constexpr uint32 flagAddr = 1U << 1;
constexpr uint32 flagStopf = 1U << 4;
constexpr uint32 flagRxne = 1U << 5;
constexpr uint32 flagTxe = 1U << 6;
constexpr uint32 flagBerr = 1U << 8;
constexpr uint32 flagArlo = 1U << 9;
constexpr uint32 flagAf = 1U << 10;
constexpr uint32 flagOvr = 1U << 11;
constexpr uint32 flagTra = 1U << 14;
constexpr uint32 cr1Start = 1U << 3;
constexpr uint32 cr1Stop = 1U << 4;
constexpr uint32 cr1Ack = 1U << 5;
constexpr uint32 cr2ErrorInterrupt = 1U << 6;
constexpr uint32 cr2EventInterrupt = 1U << 7;
constexpr uint32 cr2BufferInterrupt = 1U << 8;


I2cAdapter001::Parameters SlaveParameters() {
	I2cAdapter001::Parameters parameters;
	parameters.mode = I2cAdapter001::Mode::Slave;
	parameters.slaveAddress = 0x50;
	return parameters;
}


// One interrupt entry. The test sets the status word as the part shows it at that entry, and the handler reads it once.
void RaiseEvent(I2cAdapter001& i2c, uint32 status) {
	simI2c0.I2C_STS = status;
	i2c.IrqEventHandler();
}


// What the slave callbacks have seen, one character per call: w and r for a match (write, read), d for a byte received, o for a byte
// sent, S and T for a Stop of a write and of a read, E for an end of transfer, e for an error.
struct SlaveTrail {
	std::string events;
	uint8 received[8] = { 0 };
	uint32 receivedCount = 0;
	uint8 nextToSend = 0xA1;
	I2cAdapter001::Error lastError = I2cAdapter001::Error::None;
	uint32 errorCount = 0;
};


// The state a hold test's address-match callback needs. A callback captures one pointer to it, since a Callback::Function holds only
// a small callable inline.
struct HoldCallProbe {
	I2cAdapter001* adapter;
	SlaveTrail* trail;
	ResultStatus holdResult;
};


void AttachSlaveTrail(I2cAdapter001& i2c, SlaveTrail& trail) {
	i2c.SetOnSlaveAddressMatch([&trail](bool isRead) -> void { trail.events += isRead ? 'r' : 'w'; });
	i2c.SetOnSlaveRead([&trail](uint8 data) -> void {
		trail.events += 'd';
		trail.received[trail.receivedCount] = data;
		trail.receivedCount++;
	});
	i2c.SetOnSlaveWrite([&trail]() -> uint8 {
		trail.events += 'o';
		uint8 data = trail.nextToSend;
		trail.nextToSend++;
		return data;
	});
	i2c.SetOnSlaveStop([&trail](bool wasRead) -> void { trail.events += wasRead ? 'T' : 'S'; });
	i2c.SetOnSlaveEndTransfer([&trail]() -> void { trail.events += 'E'; });
	i2c.SetOnError([&trail](I2cAdapter001::Error errorType) -> void {
		trail.events += 'e';
		trail.lastError = errorType;
		trail.errorCount++;
	});
}


// A master configuration initializes the block: the peripheral is enabled and the acknowledge is on.
void TestMasterConfigurationEnablesPeripheral() {
	ResetRegisters();
	I2cAdapter001 i2c(CMSDK_I2C0, 48000000);
	I2cAdapter001::Parameters parameters;

	VHAL_CHECK(i2c.SetParameters(parameters) == ResultStatus::ok);
	VHAL_CHECK(simI2c0.I2C_CR1 & (1 << 0));
	VHAL_CHECK(simI2c0.I2C_CR1 & (1 << 5));
}


// A slave configuration is stored and initializes the block with the own address in OAR bits 7:1 (RM ENS001 p.120).
void TestSlaveModeIsAccepted() {
	ResetRegisters();
	I2cProbe i2c(CMSDK_I2C0, 48000000);

	VHAL_CHECK(i2c.SetParameters(SlaveParameters()) == ResultStatus::ok);
	VHAL_CHECK(i2c.StoredMode() == I2cProbe::Mode::Slave);
	VHAL_CHECK(simI2c0.I2C_CR1 & (1U << 0));
}


// The 7-bit own address goes in OAR bits 7:1, so 0x50 reads back as 0xA0 in those bits (datasheet p.120).
void TestOwnAddressIsInBitsSevenToOne() {
	ResetRegisters();
	I2cAdapter001 i2c(CMSDK_I2C0, 48000000);

	VHAL_CHECK(i2c.SetParameters(SlaveParameters()) == ResultStatus::ok);
	VHAL_CHECK_EQ(simI2c0.I2C_OAR & 0xFEU, 0xA0U);
}


// NOSTRETCH (CR1 bit 2, p.121-122) follows the clock stretching parameter. The brief's datasheet facts give no timing reason to refuse
// a slave without stretching, so it is accepted.
void TestNoStretchSlaveIsAccepted() {
	ResetRegisters();
	I2cAdapter001 i2c(CMSDK_I2C0, 48000000);
	I2cAdapter001::Parameters parameters = SlaveParameters();
	parameters.clockStretching = false;

	VHAL_CHECK(i2c.SetParameters(parameters) == ResultStatus::ok);
	VHAL_CHECK(simI2c0.I2C_CR1 & (1U << 2));
}


// The listen needs an initialized slave: an uninitialized port gives noInit and a master port gives notSupported, and neither writes
// the interrupt enables.
void TestStartSlaveListenRequiresInitializedSlave() {
	ResetRegisters();
	I2cAdapter001 unset(CMSDK_I2C0, 48000000);
	VHAL_CHECK(unset.SetSlaveListen(true) == ResultStatus::noInit);

	I2cAdapter001 master(CMSDK_I2C1, 48000000);
	VHAL_CHECK(master.SetParameters({}) == ResultStatus::ok);
	VHAL_CHECK(master.SetSlaveListen(true) == ResultStatus::notSupported);
	VHAL_CHECK_EQ(simI2c1.I2C_CR2 & cr2EventInterrupt, 0U);
}


// The listen sets ACK (CR1 bit 5), EVT_INTEN (CR2 bit 7) and ERR_INTEN (CR2 bit 6). BUF_INTEN (CR2 bit 8) stays off until the
// address-match callback has returned (p.122-123).
void TestStartSlaveListenEnablesAckEventAndError() {
	ResetRegisters();
	I2cAdapter001 i2c(CMSDK_I2C0, 48000000);
	VHAL_CHECK(i2c.SetParameters(SlaveParameters()) == ResultStatus::ok);
	simI2c0.I2C_CR1 &= ~cr1Ack;
	simI2c0.I2C_CR2 &= ~(cr2ErrorInterrupt | cr2EventInterrupt | cr2BufferInterrupt);

	VHAL_CHECK(i2c.SetSlaveListen(true) == ResultStatus::ok);
	VHAL_CHECK(simI2c0.I2C_CR1 & cr1Ack);
	VHAL_CHECK(simI2c0.I2C_CR2 & cr2EventInterrupt);
	VHAL_CHECK(simI2c0.I2C_CR2 & cr2ErrorInterrupt);
	VHAL_CHECK_EQ(simI2c0.I2C_CR2 & cr2BufferInterrupt, 0U);
}


// A write from the master: the match is reported as a write (TRA clear), each received byte is reported, and STOPF ends it with
// Stop(false) and EndTransfer.
void TestWriteTransactionCallbacks() {
	ResetRegisters();
	I2cAdapter001 i2c(CMSDK_I2C0, 48000000);
	VHAL_CHECK(i2c.SetParameters(SlaveParameters()) == ResultStatus::ok);
	VHAL_CHECK(i2c.SetSlaveListen(true) == ResultStatus::ok);
	SlaveTrail trail;
	AttachSlaveTrail(i2c, trail);

	RaiseEvent(i2c, flagAddr);
	VHAL_CHECK(simI2c0.I2C_CR2 & cr2BufferInterrupt);
	simI2c0.I2C_DR = 0x11;
	RaiseEvent(i2c, flagRxne);
	simI2c0.I2C_DR = 0x22;
	RaiseEvent(i2c, flagRxne);
	RaiseEvent(i2c, flagStopf);

	VHAL_CHECK(trail.events == "wddSE");
	VHAL_CHECK_EQ(trail.received[0], 0x11);
	VHAL_CHECK_EQ(trail.received[1], 0x22);
	VHAL_CHECK_EQ(simAddressClearCount, 1U);
}


// A read from the master: the match is reported as a read (TRA set), each byte the master clocks comes from onSlaveWrite, and the master
// NACK (AF) ends it with Stop(true) and EndTransfer.
void TestReadTransactionCallbacks() {
	ResetRegisters();
	I2cAdapter001 i2c(CMSDK_I2C0, 48000000);
	VHAL_CHECK(i2c.SetParameters(SlaveParameters()) == ResultStatus::ok);
	VHAL_CHECK(i2c.SetSlaveListen(true) == ResultStatus::ok);
	SlaveTrail trail;
	AttachSlaveTrail(i2c, trail);

	RaiseEvent(i2c, flagAddr | flagTra);
	RaiseEvent(i2c, flagTxe);
	RaiseEvent(i2c, flagTxe);
	RaiseEvent(i2c, flagAf);

	VHAL_CHECK(trail.events == "rooTE");
	VHAL_CHECK_EQ(static_cast<uint32>(simI2c0.I2C_DR), 0xA2);
	VHAL_CHECK_EQ(simAddressClearCount, 1U);
}


// A repeated START: the second match comes with no Stop before it, and it reports its own direction.
void TestRepeatedStartOrder() {
	ResetRegisters();
	I2cAdapter001 i2c(CMSDK_I2C0, 48000000);
	VHAL_CHECK(i2c.SetParameters(SlaveParameters()) == ResultStatus::ok);
	VHAL_CHECK(i2c.SetSlaveListen(true) == ResultStatus::ok);
	SlaveTrail trail;
	AttachSlaveTrail(i2c, trail);

	RaiseEvent(i2c, flagAddr);
	simI2c0.I2C_DR = 0x33;
	RaiseEvent(i2c, flagRxne);
	RaiseEvent(i2c, flagAddr | flagTra);
	RaiseEvent(i2c, flagTxe);
	RaiseEvent(i2c, flagAf);

	VHAL_CHECK(trail.events == "wdroTE");
	VHAL_CHECK_EQ(simAddressClearCount, 2U);
}


// A probe: the match is followed by a STOP with no data, so the callbacks are a write match, Stop(false) and EndTransfer.
void TestProbeGivesMatchAndStop() {
	ResetRegisters();
	I2cAdapter001 i2c(CMSDK_I2C0, 48000000);
	VHAL_CHECK(i2c.SetParameters(SlaveParameters()) == ResultStatus::ok);
	VHAL_CHECK(i2c.SetSlaveListen(true) == ResultStatus::ok);
	SlaveTrail trail;
	AttachSlaveTrail(i2c, trail);

	RaiseEvent(i2c, flagAddr);
	RaiseEvent(i2c, flagStopf);

	VHAL_CHECK(trail.events == "wSE");
	VHAL_CHECK_EQ(simAddressClearCount, 1U);
}


// The AF that ends a read is the normal end: Stop(true) and EndTransfer, no error. The STOPF that follows it reports nothing. The AF
// and STOPF clears are a write to I2C_STS_CLR, as the master path does, which the datasheet does not confirm (its RC_W0 is undefined).
void TestMasterNackEndsReadWithoutError() {
	ResetRegisters();
	I2cAdapter001 i2c(CMSDK_I2C0, 48000000);
	VHAL_CHECK(i2c.SetParameters(SlaveParameters()) == ResultStatus::ok);
	VHAL_CHECK(i2c.SetSlaveListen(true) == ResultStatus::ok);
	SlaveTrail trail;
	AttachSlaveTrail(i2c, trail);

	RaiseEvent(i2c, flagAddr | flagTra);
	RaiseEvent(i2c, flagTxe);
	RaiseEvent(i2c, flagAf);
	RaiseEvent(i2c, flagStopf);

	VHAL_CHECK(trail.events == "roTE");
	VHAL_CHECK_EQ(trail.errorCount, 0U);
}


// STOPF reports the direction stored at the match. The STOP entry carries no TRA here, so a Stop taken from TRA would report a write.
void TestStopReportsDirectionOfTheMatch() {
	ResetRegisters();
	I2cAdapter001 i2c(CMSDK_I2C0, 48000000);
	VHAL_CHECK(i2c.SetParameters(SlaveParameters()) == ResultStatus::ok);
	VHAL_CHECK(i2c.SetSlaveListen(true) == ResultStatus::ok);
	SlaveTrail trail;
	AttachSlaveTrail(i2c, trail);

	RaiseEvent(i2c, flagAddr | flagTra);
	RaiseEvent(i2c, flagTxe);
	RaiseEvent(i2c, flagStopf);

	VHAL_CHECK(trail.events == "roTE");
}


// A probe whose ADDR and STOPF arrive in one entry: the match is served first, then the Stop. The buffer interrupt ends off.
void TestAddressAndStopInOneEntry() {
	ResetRegisters();
	I2cAdapter001 i2c(CMSDK_I2C0, 48000000);
	VHAL_CHECK(i2c.SetParameters(SlaveParameters()) == ResultStatus::ok);
	VHAL_CHECK(i2c.SetSlaveListen(true) == ResultStatus::ok);
	SlaveTrail trail;
	AttachSlaveTrail(i2c, trail);

	RaiseEvent(i2c, flagAddr | flagStopf);

	VHAL_CHECK(trail.events == "wSE");
	VHAL_CHECK_EQ(simI2c0.I2C_CR2 & cr2BufferInterrupt, 0U);
	VHAL_CHECK_EQ(simAddressClearCount, 1U);
}


// A last byte and a repeated START in one entry: the byte is delivered before the new match, and no Stop comes between them.
void TestLastByteBeforeRepeatedStart() {
	ResetRegisters();
	I2cAdapter001 i2c(CMSDK_I2C0, 48000000);
	VHAL_CHECK(i2c.SetParameters(SlaveParameters()) == ResultStatus::ok);
	VHAL_CHECK(i2c.SetSlaveListen(true) == ResultStatus::ok);
	SlaveTrail trail;
	AttachSlaveTrail(i2c, trail);

	RaiseEvent(i2c, flagAddr);
	simI2c0.I2C_DR = 0x33;
	RaiseEvent(i2c, flagRxne | flagAddr | flagTra);

	VHAL_CHECK(trail.events == "wdr");
	VHAL_CHECK_EQ(trail.received[0], 0x33);
	VHAL_CHECK_EQ(simAddressClearCount, 2U);
}


// A byte and a STOP in one entry: the byte is delivered, then the Stop of its transfer.
void TestByteAndStopInOneEntry() {
	ResetRegisters();
	I2cAdapter001 i2c(CMSDK_I2C0, 48000000);
	VHAL_CHECK(i2c.SetParameters(SlaveParameters()) == ResultStatus::ok);
	VHAL_CHECK(i2c.SetSlaveListen(true) == ResultStatus::ok);
	SlaveTrail trail;
	AttachSlaveTrail(i2c, trail);

	RaiseEvent(i2c, flagAddr);
	simI2c0.I2C_DR = 0x44;
	RaiseEvent(i2c, flagRxne | flagStopf);

	VHAL_CHECK(trail.events == "wdSE");
	VHAL_CHECK_EQ(trail.received[0], 0x44);
	VHAL_CHECK_EQ(simAddressClearCount, 1U);
}


// A bus error and a match in one entry: the error is reported and the transfer aborted, then the match is served.
void TestErrorWithAddressServesMatch() {
	ResetRegisters();
	I2cAdapter001 i2c(CMSDK_I2C0, 48000000);
	VHAL_CHECK(i2c.SetParameters(SlaveParameters()) == ResultStatus::ok);
	VHAL_CHECK(i2c.SetSlaveListen(true) == ResultStatus::ok);
	SlaveTrail trail;
	AttachSlaveTrail(i2c, trail);

	RaiseEvent(i2c, flagBerr | flagAddr);

	VHAL_CHECK(trail.events == "ew");
	VHAL_CHECK(trail.lastError == I2cAdapter001::Error::MisplacedStartStop);
	VHAL_CHECK(simI2c0.I2C_CR2 & cr2BufferInterrupt);
	VHAL_CHECK_EQ(simAddressClearCount, 1U);
}


// The write-1-clear of I2C_STS_CLR: a clear of one bit leaves the other bits of the status word as they were (test assumption, see
// Ens001Sim.h).
void TestStatusClearWritesOnlyTheBitsWrittenAsOne() {
	ResetRegisters();
	simI2c0.I2C_STS = flagStopf | flagTra;
	simI2c0.I2C_STS_CLR = flagStopf;

	VHAL_CHECK_EQ(simI2c0.I2C_STS & (flagStopf | flagTra), flagTra);
}


// A bus error aborts the transfer and reports onError. The listen stays armed, and the next match is served.
void TestBusErrorAbortsTransferAndServesNext() {
	ResetRegisters();
	I2cAdapter001 i2c(CMSDK_I2C0, 48000000);
	VHAL_CHECK(i2c.SetParameters(SlaveParameters()) == ResultStatus::ok);
	VHAL_CHECK(i2c.SetSlaveListen(true) == ResultStatus::ok);
	SlaveTrail trail;
	AttachSlaveTrail(i2c, trail);

	RaiseEvent(i2c, flagAddr);
	simI2c0.I2C_DR = 0x33;
	RaiseEvent(i2c, flagRxne);
	RaiseEvent(i2c, flagBerr);
	VHAL_CHECK(trail.lastError == I2cAdapter001::Error::MisplacedStartStop);
	VHAL_CHECK(simI2c0.I2C_CR1 & cr1Ack);
	VHAL_CHECK(simI2c0.I2C_CR2 & cr2EventInterrupt);
	VHAL_CHECK(simI2c0.I2C_CR2 & cr2ErrorInterrupt);

	RaiseEvent(i2c, flagAddr);
	simI2c0.I2C_DR = 0x44;
	RaiseEvent(i2c, flagRxne);
	RaiseEvent(i2c, flagStopf);

	VHAL_CHECK(trail.events == "wdewdSE");
	VHAL_CHECK_EQ(trail.received[1], 0x44);
	VHAL_CHECK_EQ(simAddressClearCount, 2U);
}


// A bus error during a write gives onError and then nothing more for that transfer: no Stop and no EndTransfer follow it.
void TestBusErrorDuringWriteGivesErrorOnly() {
	ResetRegisters();
	I2cAdapter001 i2c(CMSDK_I2C0, 48000000);
	VHAL_CHECK(i2c.SetParameters(SlaveParameters()) == ResultStatus::ok);
	VHAL_CHECK(i2c.SetSlaveListen(true) == ResultStatus::ok);
	SlaveTrail trail;
	AttachSlaveTrail(i2c, trail);

	RaiseEvent(i2c, flagAddr);
	simI2c0.I2C_DR = 0x55;
	RaiseEvent(i2c, flagRxne);
	RaiseEvent(i2c, flagBerr);

	VHAL_CHECK(trail.events == "wde");
	VHAL_CHECK(trail.lastError == I2cAdapter001::Error::MisplacedStartStop);
	VHAL_CHECK_EQ(trail.errorCount, 1U);
}


// Arbitration loss and overrun each abort the transfer with their own error, and the listen serves the next match after each.
void TestArbitrationLossAndOverrunAbortTransfer() {
	ResetRegisters();
	I2cAdapter001 i2c(CMSDK_I2C0, 48000000);
	VHAL_CHECK(i2c.SetParameters(SlaveParameters()) == ResultStatus::ok);
	VHAL_CHECK(i2c.SetSlaveListen(true) == ResultStatus::ok);
	SlaveTrail trail;
	AttachSlaveTrail(i2c, trail);

	RaiseEvent(i2c, flagAddr);
	RaiseEvent(i2c, flagArlo);
	VHAL_CHECK(trail.lastError == I2cAdapter001::Error::ArbitrationLost);
	RaiseEvent(i2c, flagAddr);
	RaiseEvent(i2c, flagOvr);
	VHAL_CHECK(trail.lastError == I2cAdapter001::Error::OverUnderRun);
	RaiseEvent(i2c, flagAddr);
	RaiseEvent(i2c, flagStopf);

	VHAL_CHECK(trail.events == "wewewSE");
	VHAL_CHECK_EQ(trail.errorCount, 2U);
}


// The error handler reports a slave error without the master's STOP: the listen stays armed and no STOP bit is set.
void TestErrorHandlerSkipsMasterStop() {
	ResetRegisters();
	I2cAdapter001 i2c(CMSDK_I2C0, 48000000);
	VHAL_CHECK(i2c.SetParameters(SlaveParameters()) == ResultStatus::ok);
	VHAL_CHECK(i2c.SetSlaveListen(true) == ResultStatus::ok);
	SlaveTrail trail;
	AttachSlaveTrail(i2c, trail);

	simI2c0.I2C_STS = flagBerr;
	i2c.IrqErrorHandler();

	VHAL_CHECK(trail.lastError == I2cAdapter001::Error::MisplacedStartStop);
	VHAL_CHECK_EQ(simI2c0.I2C_CR1 & cr1Stop, 0U);
	VHAL_CHECK(simI2c0.I2C_CR2 & cr2EventInterrupt);
}


// StopSlaveListen turns EVT, BUF and ERR off and clears ACK in one critical section.
void TestStopSlaveListenDisablesAndNacks() {
	ResetRegisters();
	I2cAdapter001 i2c(CMSDK_I2C0, 48000000);
	VHAL_CHECK(i2c.SetParameters(SlaveParameters()) == ResultStatus::ok);
	VHAL_CHECK(i2c.SetSlaveListen(true) == ResultStatus::ok);
	uint32 enters = simCriticalEnters;

	VHAL_CHECK(i2c.SetSlaveListen(false) == ResultStatus::ok);
	VHAL_CHECK_EQ(simCriticalEnters - enters, 1U);
	VHAL_CHECK_EQ(simI2c0.I2C_CR2 & (cr2ErrorInterrupt | cr2EventInterrupt | cr2BufferInterrupt), 0U);
	VHAL_CHECK_EQ(simI2c0.I2C_CR1 & cr1Ack, 0U);
}


// A stop inside the address-match callback leaves nothing armed: BUF is not enabled after the callback, and later entries run nothing.
void TestStopInsideMatchLeavesNothingArmed() {
	ResetRegisters();
	I2cAdapter001 i2c(CMSDK_I2C0, 48000000);
	VHAL_CHECK(i2c.SetParameters(SlaveParameters()) == ResultStatus::ok);
	VHAL_CHECK(i2c.SetSlaveListen(true) == ResultStatus::ok);
	SlaveTrail trail;
	AttachSlaveTrail(i2c, trail);
	i2c.SetOnSlaveAddressMatch([&i2c, &trail](bool isRead) -> void {
		trail.events += isRead ? 'r' : 'w';
		i2c.SetSlaveListen(false);
	});

	RaiseEvent(i2c, flagAddr);
	VHAL_CHECK_EQ(simI2c0.I2C_CR2 & (cr2ErrorInterrupt | cr2EventInterrupt | cr2BufferInterrupt), 0U);
	VHAL_CHECK_EQ(simI2c0.I2C_CR1 & cr1Ack, 0U);
	RaiseEvent(i2c, flagRxne);
	RaiseEvent(i2c, flagStopf);

	VHAL_CHECK(trail.events == "w");
}


// A stop without a listen serves nothing: the match that follows reports no callback.
void TestStopWithoutListenServesNothing() {
	ResetRegisters();
	I2cAdapter001 i2c(CMSDK_I2C0, 48000000);
	VHAL_CHECK(i2c.SetParameters(SlaveParameters()) == ResultStatus::ok);
	SlaveTrail trail;
	AttachSlaveTrail(i2c, trail);

	VHAL_CHECK(i2c.SetSlaveListen(false) == ResultStatus::ok);
	RaiseEvent(i2c, flagAddr);

	VHAL_CHECK(trail.events == "");
}


// SetParameters is refused with busy while the listen is armed: its software reset would stop the listen. Once the listen has
// stopped, the parameters are accepted.
void TestSetParametersBusyWhileListening() {
	ResetRegisters();
	I2cAdapter001 i2c(CMSDK_I2C0, 48000000);
	VHAL_CHECK(i2c.SetParameters(SlaveParameters()) == ResultStatus::ok);
	VHAL_CHECK(i2c.SetSlaveListen(true) == ResultStatus::ok);
	uint32 control1 = simI2c0.I2C_CR1;

	VHAL_CHECK(i2c.SetParameters(SlaveParameters()) == ResultStatus::busy);
	VHAL_CHECK_EQ(simI2c0.I2C_CR1, control1);
	VHAL_CHECK(simI2c0.I2C_CR2 & cr2EventInterrupt);

	VHAL_CHECK(i2c.SetSlaveListen(false) == ResultStatus::ok);
	VHAL_CHECK(i2c.SetParameters(SlaveParameters()) == ResultStatus::ok);
}


// The ENS001 cannot hold the bus (p.116-117: ADDR is cleared by the SR read that the interrupt must make), so HoldSlave is
// notSupported inside the callback too, and the match goes on.
void TestHoldSlaveIsNotSupported() {
	ResetRegisters();
	I2cAdapter001 i2c(CMSDK_I2C0, 48000000);
	VHAL_CHECK(i2c.SetParameters(SlaveParameters()) == ResultStatus::ok);
	VHAL_CHECK(i2c.SetSlaveListen(true) == ResultStatus::ok);
	VHAL_CHECK(!i2c.SupportsSlaveHold());
	VHAL_CHECK(i2c.HoldSlave() == ResultStatus::notSupported);
	SlaveTrail trail;
	AttachSlaveTrail(i2c, trail);
	// The callback captures one pointer, which fits the callback's storage.
	HoldCallProbe probe = { &i2c, &trail, ResultStatus::ok };
	i2c.SetOnSlaveAddressMatch([&probe](bool isRead) -> void {
		probe.trail->events += isRead ? 'r' : 'w';
		probe.holdResult = probe.adapter->HoldSlave();
	});

	RaiseEvent(i2c, flagAddr);
	simI2c0.I2C_DR = 0x33;
	RaiseEvent(i2c, flagRxne);

	VHAL_CHECK(probe.holdResult == ResultStatus::notSupported);
	VHAL_CHECK(trail.events == "wd");
}


// ReleaseSlave has nothing to release: it returns ok, runs no callback and changes no interrupt enable.
void TestReleaseSlaveDoesNothing() {
	ResetRegisters();
	I2cAdapter001 i2c(CMSDK_I2C0, 48000000);
	VHAL_CHECK(i2c.SetParameters(SlaveParameters()) == ResultStatus::ok);
	VHAL_CHECK(i2c.SetSlaveListen(true) == ResultStatus::ok);
	SlaveTrail trail;
	AttachSlaveTrail(i2c, trail);
	uint32 control2 = simI2c0.I2C_CR2;

	VHAL_CHECK(i2c.ReleaseSlave() == ResultStatus::ok);
	VHAL_CHECK_EQ(simI2c0.I2C_CR2, control2);
	VHAL_CHECK(trail.events == "");
}


// Master starts refuse with busy on a slave port, blocking and asynchronous, and write no register and start no transfer.
void TestMasterStartsRefusedInSlaveMode() {
	ResetRegisters();
	I2cProbe i2c(CMSDK_I2C0, 48000000);
	VHAL_CHECK(i2c.SetParameters(SlaveParameters()) == ResultStatus::ok);
	uint32 control1 = simI2c0.I2C_CR1;
	uint32 control2 = simI2c0.I2C_CR2;
	uint8 data[1] = { 0x55 };
	uint8 readData[1] = { 0 };
	uint8 list[1] = { 0 };

	VHAL_CHECK(i2c.WriteByteArray(0x50, 0x10, 1, data, 1) == ResultStatus::busy);
	VHAL_CHECK(i2c.ReadByteArray(0x50, 0x10, 1, readData, 1) == ResultStatus::busy);
	VHAL_CHECK(i2c.WriteByteArrayAsync(0x50, 0x10, 1, data, 1) == ResultStatus::busy);
	VHAL_CHECK(i2c.ReadByteArrayAsync(0x50, 0x10, 1, readData, 1) == ResultStatus::busy);
	VHAL_CHECK(i2c.CheckDevice(0x50, 1) == ResultStatus::busy);
	VHAL_CHECK(i2c.CheckDeviceAsync(0x50, 1) == ResultStatus::busy);
	Result<uint8> scan = i2c.Scan(list, 1);
	VHAL_CHECK(scan.IsErr() && scan.Error() == ResultStatus::busy);
	Result<uint8> scanAsync = i2c.ScanAsync(list, 1);
	VHAL_CHECK(scanAsync.IsErr() && scanAsync.Error() == ResultStatus::busy);
	VHAL_CHECK(i2c.State() == ResultStatus::ready);
	VHAL_CHECK_EQ(simI2c0.I2C_CR1, control1);
	VHAL_CHECK_EQ(simI2c0.I2C_CR2, control2);
	VHAL_CHECK_EQ(static_cast<uint32>(simI2c0.I2C_DR), 0U);
}


// A slave session that was stopped, then the port set back to Master: a blocking write runs and sends the register and the data.
void TestMasterModeUnchanged() {
	ResetRegisters();
	I2cProbe i2c(CMSDK_I2C0, 48000000);
	VHAL_CHECK(i2c.SetParameters(SlaveParameters()) == ResultStatus::ok);
	VHAL_CHECK(i2c.SetSlaveListen(true) == ResultStatus::ok);
	RaiseEvent(i2c, flagAddr);
	RaiseEvent(i2c, flagStopf);
	VHAL_CHECK(i2c.SetSlaveListen(false) == ResultStatus::ok);
	VHAL_CHECK(i2c.SetParameters({}) == ResultStatus::ok);
	VHAL_CHECK(i2c.StoredMode() == I2cProbe::Mode::Master);

	simI2c0.I2C_STS = (1 << 0) | (1 << 1) | (1 << 2) | (1 << 6);
	uint8 data[1] = { 0x55 };
	VHAL_CHECK(i2c.WriteByteArray(0x50, 0x10, 1, data, 1) == ResultStatus::ok);
	VHAL_CHECK_EQ(static_cast<uint32>(simI2c0.I2C_DR), 0x55U);
}


// The asynchronous write after the same slave session runs through its events, one status per entry.
void TestMasterAsyncWriteAfterSlaveSession() {
	ResetRegisters();
	I2cProbe i2c(CMSDK_I2C0, 48000000);
	VHAL_CHECK(i2c.SetParameters(SlaveParameters()) == ResultStatus::ok);
	VHAL_CHECK(i2c.SetSlaveListen(true) == ResultStatus::ok);
	RaiseEvent(i2c, flagAddr);
	RaiseEvent(i2c, flagStopf);
	VHAL_CHECK(i2c.SetSlaveListen(false) == ResultStatus::ok);
	VHAL_CHECK(i2c.SetParameters({}) == ResultStatus::ok);
	VHAL_CHECK(i2c.StoredMode() == I2cProbe::Mode::Master);

	bool completed = false;
	uint8 data[1] = { 0x55 };
	i2c.SetOnComplete([&completed]() -> void { completed = true; });
	VHAL_CHECK(i2c.WriteByteArrayAsync(0x50, 0x10, 1, data, 1) == ResultStatus::ok);

	RaiseEvent(i2c, 1U << 0);  // START: device address for write
	RaiseEvent(i2c, flagAddr); // ADDR: register address phase
	RaiseEvent(i2c, flagTxe);  // register address byte
	RaiseEvent(i2c, flagTxe);  // register address sent: the data byte
	RaiseEvent(i2c, 1U << 2);  // BTF: the data byte is out, so STOP

	VHAL_CHECK(completed);
	VHAL_CHECK_EQ(static_cast<uint32>(simI2c0.I2C_DR), 0x55U);
	VHAL_CHECK(i2c.State() == ResultStatus::ready);
}


// A master asynchronous read after a slave session: the START, the register address, the repeated START and the one data byte.
void TestMasterAsyncReadAfterSlaveSession() {
	ResetRegisters();
	I2cProbe i2c(CMSDK_I2C0, 48000000);
	VHAL_CHECK(i2c.SetParameters(SlaveParameters()) == ResultStatus::ok);
	VHAL_CHECK(i2c.SetSlaveListen(true) == ResultStatus::ok);
	RaiseEvent(i2c, flagAddr);
	RaiseEvent(i2c, flagStopf);
	VHAL_CHECK(i2c.SetSlaveListen(false) == ResultStatus::ok);
	VHAL_CHECK(i2c.SetParameters({}) == ResultStatus::ok);

	bool completed = false;
	uint8 readData[1] = { 0 };
	i2c.SetOnComplete([&completed]() -> void { completed = true; });
	VHAL_CHECK(i2c.ReadByteArrayAsync(0x50, 0x10, 1, readData, 1) == ResultStatus::ok);
	VHAL_CHECK(i2c.State() == ResultStatus::busy);

	RaiseEvent(i2c, 1U << 0);   // START: device address for write
	RaiseEvent(i2c, flagAddr);  // ADDR: register address phase
	RaiseEvent(i2c, flagTxe);   // register address byte
	RaiseEvent(i2c, flagTxe);   // register address sent: repeated START
	RaiseEvent(i2c, 1U << 0);   // START: device address for read
	RaiseEvent(i2c, flagAddr);  // ADDR: NACK and STOP for the single byte
	simI2c0.I2C_DR = 0x7E;
	RaiseEvent(i2c, flagRxne);  // the byte

	VHAL_CHECK(completed);
	VHAL_CHECK_EQ(readData[0], 0x7E);
	VHAL_CHECK(i2c.State() == ResultStatus::ready);
}


// An acknowledge failure ends an asynchronous write: onError reports it, Await returns error. The next write starts, sets busy, the
// START bit and the event and error interrupts, and then completes with its byte on the bus.
void TestAsyncWriteStartsAfterAnError() {
	ResetRegisters();
	I2cProbe i2c(CMSDK_I2C0, 48000000);
	VHAL_CHECK(i2c.SetParameters({}) == ResultStatus::ok);

	uint32 errorCount = 0;
	I2cAdapter001::Error lastError = I2cAdapter001::Error::None;
	i2c.SetOnError([&errorCount, &lastError](I2cAdapter001::Error errorType) -> void {
		lastError = errorType;
		errorCount++;
	});
	bool completed = false;
	i2c.SetOnComplete([&completed]() -> void { completed = true; });
	uint8 data[1] = { 0x55 };
	VHAL_CHECK(i2c.WriteByteArrayAsync(0x50, 0x10, 1, data, 1) == ResultStatus::ok);

	RaiseEvent(i2c, 1U << 0);  // START: device address for write
	simI2c0.I2C_STS = flagAf;  // AF: the device does not acknowledge its address, on the error interrupt
	i2c.IrqErrorHandler();

	VHAL_CHECK_EQ(errorCount, 1U);
	VHAL_CHECK(lastError == I2cAdapter001::Error::AcknowledgeFailure);
	VHAL_CHECK(i2c.Await() == ResultStatus::error);

	// The hardware clears START when the condition is sent; the simulator does not, so the bit is cleared before the restart.
	simI2c0.I2C_CR1 &= ~cr1Start;
	VHAL_CHECK(i2c.WriteByteArrayAsync(0x50, 0x10, 1, data, 1) == ResultStatus::ok);
	VHAL_CHECK(i2c.State() == ResultStatus::busy);
	VHAL_CHECK(simI2c0.I2C_CR1 & cr1Start);
	VHAL_CHECK(simI2c0.I2C_CR2 & cr2EventInterrupt);
	VHAL_CHECK(simI2c0.I2C_CR2 & cr2ErrorInterrupt);

	RaiseEvent(i2c, 1U << 0);  // START: device address for write
	RaiseEvent(i2c, flagAddr); // ADDR: register address phase
	RaiseEvent(i2c, flagTxe);  // register address byte
	RaiseEvent(i2c, flagTxe);  // register address sent: the data byte
	RaiseEvent(i2c, 1U << 2);  // BTF: the data byte is out, so STOP

	VHAL_CHECK(completed);
	VHAL_CHECK_EQ(static_cast<uint32>(simI2c0.I2C_DR), 0x55U);
	VHAL_CHECK(i2c.Await() == ResultStatus::ok);
	VHAL_CHECK(i2c.State() == ResultStatus::ready);
}


// An acknowledge failure ends an asynchronous read: onError reports it, Await returns error. The next read starts, sets busy, the
// START bit and the event and error interrupts, and then completes with the byte it receives.
void TestAsyncReadStartsAfterAnError() {
	ResetRegisters();
	I2cProbe i2c(CMSDK_I2C0, 48000000);
	VHAL_CHECK(i2c.SetParameters({}) == ResultStatus::ok);

	uint32 errorCount = 0;
	I2cAdapter001::Error lastError = I2cAdapter001::Error::None;
	i2c.SetOnError([&errorCount, &lastError](I2cAdapter001::Error errorType) -> void {
		lastError = errorType;
		errorCount++;
	});
	bool completed = false;
	i2c.SetOnComplete([&completed]() -> void { completed = true; });
	uint8 readData[1] = { 0 };
	VHAL_CHECK(i2c.ReadByteArrayAsync(0x50, 0x10, 1, readData, 1) == ResultStatus::ok);

	RaiseEvent(i2c, 1U << 0);  // START: device address for write
	simI2c0.I2C_STS = flagAf;  // AF: the device does not acknowledge its address, on the error interrupt
	i2c.IrqErrorHandler();

	VHAL_CHECK_EQ(errorCount, 1U);
	VHAL_CHECK(lastError == I2cAdapter001::Error::AcknowledgeFailure);
	VHAL_CHECK(i2c.Await() == ResultStatus::error);

	// The hardware clears START when the condition is sent; the simulator does not, so the bit is cleared before the restart.
	simI2c0.I2C_CR1 &= ~cr1Start;
	VHAL_CHECK(i2c.ReadByteArrayAsync(0x50, 0x10, 1, readData, 1) == ResultStatus::ok);
	VHAL_CHECK(i2c.State() == ResultStatus::busy);
	VHAL_CHECK(simI2c0.I2C_CR1 & cr1Start);
	VHAL_CHECK(simI2c0.I2C_CR2 & cr2EventInterrupt);
	VHAL_CHECK(simI2c0.I2C_CR2 & cr2ErrorInterrupt);

	RaiseEvent(i2c, 1U << 0);   // START: device address for write
	RaiseEvent(i2c, flagAddr);  // ADDR: register address phase
	RaiseEvent(i2c, flagTxe);   // register address byte
	RaiseEvent(i2c, flagTxe);   // register address sent: repeated START
	RaiseEvent(i2c, 1U << 0);   // START: device address for read
	RaiseEvent(i2c, flagAddr);  // ADDR: NACK and STOP for the single byte
	simI2c0.I2C_DR = 0x7E;
	RaiseEvent(i2c, flagRxne);  // the byte

	VHAL_CHECK(completed);
	VHAL_CHECK_EQ(readData[0], 0x7E);
	VHAL_CHECK(i2c.Await() == ResultStatus::ok);
	VHAL_CHECK(i2c.State() == ResultStatus::ready);
}


// Deinitialization turns the peripheral and its event, error and buffer interrupts off. The clock gate stays on, because the BSP
// owns the clock. The speed field and the other instance are left as they were, and no STOP is generated without a transfer.
void TestDeinitializationTurnsPeripheralOff() {
	ResetRegisters();
	I2cAdapter001 i2c(CMSDK_I2C0, 48000000);
	VHAL_CHECK(i2c.SetParameters({}) == ResultStatus::ok);
	simI2c0.I2C_CR2 |= (1 << 6) | (1 << 7) | (1 << 8);
	uint32 speedSelection = simI2c0.I2C_CR2 & 0x3F;
	simI2c1.I2C_CR1 = (1 << 0) | (1 << 5);

	VHAL_CHECK(i2c.Deinitialization() == ResultStatus::ok);
	VHAL_CHECK_EQ(simI2c0.I2C_CR1 & (1 << 0), 0);
	VHAL_CHECK_EQ(simI2c0.I2C_CR1 & (1 << 4), 0);
	VHAL_CHECK_EQ(simI2c0.I2C_CR2 & ((1 << 6) | (1 << 7) | (1 << 8)), 0);
	VHAL_CHECK_EQ(simI2c0.I2C_CR2 & 0x3F, speedSelection);
	VHAL_CHECK_EQ(simSyscon.APB_CLKEN & (1 << 4), 1 << 4);
	VHAL_CHECK_EQ(simI2c1.I2C_CR1, (1 << 0) | (1 << 5));
}


// Deinitialization ends a running asynchronous transfer: a STOP is generated, its interrupts are disabled, and its state is
// ready again.
void TestDeinitializationEndsAsyncTransfer() {
	ResetRegisters();
	I2cProbe i2c(CMSDK_I2C0, 48000000);
	VHAL_CHECK(i2c.SetParameters({}) == ResultStatus::ok);
	uint8 data[1] = { 0x55 };
	VHAL_CHECK(i2c.WriteByteArrayAsync(0x50, 0x10, 1, data, 1) == ResultStatus::ok);
	VHAL_CHECK(i2c.State() == ResultStatus::busy);

	VHAL_CHECK(i2c.Deinitialization() == ResultStatus::ok);
	VHAL_CHECK(simI2c0.I2C_CR1 & (1 << 4));
	VHAL_CHECK_EQ(simI2c0.I2C_CR2 & ((1 << 6) | (1 << 7) | (1 << 8)), 0);
	VHAL_CHECK(i2c.State() == ResultStatus::ready);
}


// After Deinitialization every operation that returns a status refuses with noInit and writes no register. A following
// SetParameters works again. The status bits are set so that a transfer which still ran would end, and not poll forever.
void TestDeinitializedRefusesAndRestores() {
	ResetRegisters();
	I2cProbe i2c(CMSDK_I2C0, 48000000);
	VHAL_CHECK(i2c.SetParameters({}) == ResultStatus::ok);
	VHAL_CHECK(i2c.Deinitialization() == ResultStatus::ok);
	simI2c0.I2C_STS = (1 << 0) | (1 << 1) | (1 << 2) | (1 << 5) | (1 << 6);
	uint32 control1 = simI2c0.I2C_CR1;
	uint32 control2 = simI2c0.I2C_CR2;
	uint8 data[1] = { 0x55 };
	uint8 readData[1] = { 0 };

	VHAL_CHECK(i2c.CheckDevice(0x50, 1) == ResultStatus::noInit);
	VHAL_CHECK(i2c.CheckDeviceAsync(0x50, 1) == ResultStatus::noInit);
	Result<uint8> scan = i2c.Scan(readData, 1);
	VHAL_CHECK(scan.IsErr() && scan.Error() == ResultStatus::noInit);
	Result<uint8> scanAsync = i2c.ScanAsync(readData, 1);
	VHAL_CHECK(scanAsync.IsErr() && scanAsync.Error() == ResultStatus::noInit);
	VHAL_CHECK(i2c.WriteByteArray(0x50, 0x10, 1, data, 1) == ResultStatus::noInit);
	VHAL_CHECK(i2c.ReadByteArray(0x50, 0x10, 1, readData, 1) == ResultStatus::noInit);
	VHAL_CHECK(i2c.WriteByteArrayAsync(0x50, 0x10, 1, data, 1) == ResultStatus::noInit);
	VHAL_CHECK(i2c.ReadByteArrayAsync(0x50, 0x10, 1, readData, 1) == ResultStatus::noInit);
	VHAL_CHECK(i2c.Await() == ResultStatus::noInit);
	VHAL_CHECK_EQ(simI2c0.I2C_CR1, control1);
	VHAL_CHECK_EQ(simI2c0.I2C_CR2, control2);
	VHAL_CHECK_EQ(static_cast<uint32>(simI2c0.I2C_DR), 0);

	VHAL_CHECK(i2c.SetParameters({}) == ResultStatus::ok);
	VHAL_CHECK(i2c.WriteByteArray(0x50, 0x10, 1, data, 1) == ResultStatus::ok);
	VHAL_CHECK_EQ(static_cast<uint32>(simI2c0.I2C_DR), 0x55);
}


// After Deinitialization and a new SetParameters the asynchronous write runs through its events, one status per entry.
void TestDeinitializedAsyncWriteRuns() {
	ResetRegisters();
	I2cProbe i2c(CMSDK_I2C0, 48000000);
	VHAL_CHECK(i2c.SetParameters({}) == ResultStatus::ok);
	VHAL_CHECK(i2c.Deinitialization() == ResultStatus::ok);
	VHAL_CHECK(i2c.SetParameters({}) == ResultStatus::ok);
	uint8 data[1] = { 0x55 };

	VHAL_CHECK(i2c.WriteByteArrayAsync(0x50, 0x10, 1, data, 1) == ResultStatus::ok);
	RaiseEvent(i2c, 1U << 0);  // START: device address for write
	RaiseEvent(i2c, flagAddr); // ADDR: register address phase
	RaiseEvent(i2c, flagTxe);  // register address byte
	RaiseEvent(i2c, flagTxe);  // register address sent: the data byte
	RaiseEvent(i2c, 1U << 2);  // BTF: the data byte is out, so STOP
	VHAL_CHECK_EQ(static_cast<uint32>(simI2c0.I2C_DR), 0x55U);
	VHAL_CHECK(i2c.State() == ResultStatus::ready);
}


// A before-hook that refuses stops Deinitialization with its status and changes nothing: the peripheral and its interrupts stay
// on, and the state stays initialized.
void TestFailingBeforeHookChangesNothing() {
	ResetRegisters();
	I2cProbe i2c(CMSDK_I2C0, 48000000);
	VHAL_CHECK(i2c.SetParameters({}) == ResultStatus::ok);
	simI2c0.I2C_CR2 |= (1 << 7);
	uint32 control1 = simI2c0.I2C_CR1;
	uint32 control2 = simI2c0.I2C_CR2;
	i2c.beforePeripheryDeinitialization = []() -> ResultStatus { return ResultStatus::busy; };

	VHAL_CHECK(i2c.Deinitialization() == ResultStatus::busy);
	VHAL_CHECK_EQ(simI2c0.I2C_CR1, control1);
	VHAL_CHECK_EQ(simI2c0.I2C_CR2, control2);
	VHAL_CHECK(i2c.CheckDevice(0x50, 1) == ResultStatus::notSupported);
}


// The hooks run in order: the before-hook, then the port's part (the peripheral is already off when the after-hook runs), then the
// after-hook.
void TestHooksRunInOrder() {
	ResetRegisters();
	I2cAdapter001 i2c(CMSDK_I2C0, 48000000);
	VHAL_CHECK(i2c.SetParameters({}) == ResultStatus::ok);
	// The hooks write into one trail, which the lambdas capture by reference: a Callback::Function holds two pointers' worth of state.
	struct HookTrail {
		int step = 0;
		int beforeStep = 0;
		int afterStep = 0;
		uint32 peripheralAtAfter = 1;
	};
	HookTrail trail;
	int& beforeStep = trail.beforeStep;
	int& afterStep = trail.afterStep;
	uint32& peripheralAtAfter = trail.peripheralAtAfter;
	i2c.beforePeripheryDeinitialization = [&trail]() -> ResultStatus { trail.beforeStep = ++trail.step; return ResultStatus::ok; };
	i2c.afterPeripheryDeinitialization = [&trail]() -> ResultStatus {
		trail.afterStep = ++trail.step;
		trail.peripheralAtAfter = simI2c0.I2C_CR1 & (1 << 0);
		return ResultStatus::ok;
	};

	VHAL_CHECK(i2c.Deinitialization() == ResultStatus::ok);
	VHAL_CHECK_EQ(beforeStep, 1);
	VHAL_CHECK_EQ(afterStep, 2);
	VHAL_CHECK_EQ(peripheralAtAfter, 0);
}


// An initialized adapter turns the peripheral off when it is destroyed.
void TestDestructorTurnsInitializedPeripheralOff() {
	ResetRegisters();
	{
		I2cAdapter001 i2c(CMSDK_I2C0, 48000000);
		VHAL_CHECK(i2c.SetParameters({}) == ResultStatus::ok);
	}

	VHAL_CHECK_EQ(simI2c0.I2C_CR1 & (1 << 0), 0);
}


// An adapter that was never initialized leaves the peripheral as it finds it when it is destroyed.
void TestDestructorLeavesNeverInitializedPeripheral() {
	ResetRegisters();
	{
		I2cAdapter001 i2c(CMSDK_I2C0, 48000000);
		simI2c0.I2C_CR1 = (1 << 0);
	}

	VHAL_CHECK_EQ(simI2c0.I2C_CR1 & (1 << 0), 1 << 0);
}


}


int main() {
	TestMasterConfigurationEnablesPeripheral();
	TestSlaveModeIsAccepted();
	TestOwnAddressIsInBitsSevenToOne();
	TestNoStretchSlaveIsAccepted();
	TestStartSlaveListenRequiresInitializedSlave();
	TestStartSlaveListenEnablesAckEventAndError();
	TestWriteTransactionCallbacks();
	TestReadTransactionCallbacks();
	TestRepeatedStartOrder();
	TestProbeGivesMatchAndStop();
	TestMasterNackEndsReadWithoutError();
	TestStopReportsDirectionOfTheMatch();
	TestAddressAndStopInOneEntry();
	TestLastByteBeforeRepeatedStart();
	TestByteAndStopInOneEntry();
	TestErrorWithAddressServesMatch();
	TestStatusClearWritesOnlyTheBitsWrittenAsOne();
	TestBusErrorAbortsTransferAndServesNext();
	TestArbitrationLossAndOverrunAbortTransfer();
	TestErrorHandlerSkipsMasterStop();
	TestStopSlaveListenDisablesAndNacks();
	TestStopInsideMatchLeavesNothingArmed();
	TestStopWithoutListenServesNothing();
	TestBusErrorDuringWriteGivesErrorOnly();
	TestSetParametersBusyWhileListening();
	TestHoldSlaveIsNotSupported();
	TestReleaseSlaveDoesNothing();
	TestMasterStartsRefusedInSlaveMode();
	TestMasterModeUnchanged();
	TestMasterAsyncWriteAfterSlaveSession();
	TestMasterAsyncReadAfterSlaveSession();
	TestAsyncWriteStartsAfterAnError();
	TestAsyncReadStartsAfterAnError();
	TestDeinitializationTurnsPeripheralOff();
	TestDeinitializationEndsAsyncTransfer();
	TestDeinitializedRefusesAndRestores();
	TestDeinitializedAsyncWriteRuns();
	TestFailingBeforeHookChangesNothing();
	TestHooksRunInOrder();
	TestDestructorTurnsInitializedPeripheralOff();
	TestDestructorLeavesNeverInitializedPeripheral();

	return VhalCheck::Finish("TestI2CAdapter001");
}
