#include <DemoUartI2cTest/DemoUartI2cTest.h>
#include <Bsp.h>
#include <Adapter/Port/Nordic/NRF52/UartAdapterNRF52.h>
#include <Adapter/Port/Nordic/NRF52/I2cAdapterNRF52.h>
#include <Protocols/Rtt/RttChannel.h>
#include <array>


// The pins of the test, as pin numbers (port * 32 + pin). The lead confirms them against the board before the first run.
//   uartPin: P0.06. The UART transmit and receive are both on this pin (single-wire loopback). The nRF52840 gives each PSEL register its own
//            pin, and the transmitter and the receiver of one UARTE may share a pin: the TXD output drives it and the RXD input reads it.
//   i2cSclPin, i2cSdaPin: P0.17 and P0.20, the I2C master (TWIM0).
//   slaveSclPin, slaveSdaPin: P0.22 and P0.24, the test slave (TWIS1). The slave pins must be jumpered to the master pins (P0.22 to P0.17,
//            P0.24 to P0.20). Both peripherals on one pad is not something the MDK or nrfx describe, and on the board the TWIM then timed
//            out on every transfer, so the test does not do it.
// The forbidden pins are not used: P0.02, P1.11, P1.13, P1.15 (the flash), P0.13 (the rail), P0.18 (reset), P0.09 and P0.10 (NFC), and
// the USB pins.
namespace DemoUartI2cTest {
namespace {


constexpr uint32 uartPin = 6U;
constexpr uint32 i2cSclPin = 17U;
constexpr uint32 i2cSdaPin = 20U;
constexpr uint32 slaveSclPin = 22U;
constexpr uint32 slaveSdaPin = 24U;


// The timeouts of the waits, in milliseconds.
constexpr uint32 uartTimeoutMs = 200U;
constexpr uint32 uartWaitMs = 500U;
constexpr uint32 i2cWaitMs = 500U;

// The UART bit time of the framing and parity tests is taken from the bit rate below, driven by the DWT cycle counter.
constexpr uint32 bitBangBaud = 9600U;

// The idle time before the bit-banged frames (about five frame times at 9600 baud), and the good frame sent after the framing error.
constexpr uint32 idleLineMs = 5U;
constexpr uint8 goodFrameValue = 0x5AU;

// The I2C slave address of the test slave, and the sizes of its buffers.
constexpr uint8 slaveAddress = 0x50U;
constexpr uint32 slaveBufferBytes = 512U;
constexpr uint32 longTransferBytes = 255U;
constexpr uint8 registerAddress = 0x10U;

// The byte counts of the NACK and of the short transfers.
constexpr uint32 shortBytes = 4U;
constexpr uint32 loopbackBytes = 32U;

// The console: RTT channel 0, 1 KB up and 64 bytes down. System::console writes to it through the handler set in Run.
RttChannel<1024, 64> rtt;

// The test counts of the summary.
uint32 passCount = 0;
uint32 failCount = 0;

// The errors the UART reports: the last error and the count of each kind, written by the callback.
UartAdapterNRF52::Error lastUartError = UartAdapterNRF52::Error::None;
uint32 parityErrorCount = 0;
uint32 frameErrorCount = 0;

// The adapters. The UARTE is UARTE0, the master is TWIM0, and the slave is TWIS1 (the TWIM0 and TWIS0 share one instance).
UartAdapterNRF52 uart(NRF_UARTE0, UartAdapterNRF52::Pins{ .txd = uartPin, .rxd = uartPin });
I2cAdapterNRF52 i2c(NRF_TWIM0, I2cAdapterNRF52::Pins{ .scl = i2cSclPin, .sda = i2cSdaPin });

// The buffers of the tests: the UART pattern in RAM, a pattern in flash for the bounce path, and the I2C buffers.
alignas(4) std::array<uint8, loopbackBytes> uartTransmit{};
alignas(4) std::array<uint8, loopbackBytes> uartReceive{};
alignas(4) std::array<uint8, slaveBufferBytes> masterTransmit{};
alignas(4) std::array<uint8, slaveBufferBytes> masterReceive{};

// The pattern of the flash: a const array, which is placed in flash, so EasyDMA cannot read it.
constexpr std::array<uint8, loopbackBytes> flashPattern{
	0x5A, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F,
	0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1D, 0x1E, 0x1F
};

// The slave: the buffers that the TWIS1 interrupt fills and sends. The interrupt sets the flags, which the test reads after a transfer.
alignas(4) uint8 slaveReceive[slaveBufferBytes]{};
alignas(4) uint8 slaveTransmit[slaveBufferBytes]{};
volatile uint32 slaveTransmitCount = 0;
volatile uint32 slaveReceivedCount = 0;
volatile uint32 slaveSentCount = 0;
volatile bool slaveStopped = false;
volatile uint32 slaveErrorSource = 0;


// The console of System, which the handler routes to rtt.
Console& Out() {
	return System::console;
}


void PrintStatus(ResultStatus status) {
	Out() << "status " << static_cast<uint32>(status);
}


// Records a check: prints PASS or FAIL with the name, and counts it.
void Report(const char* name, bool passed) {
	if(passed) {
		passCount++;
		Out() << "PASS " << name << Console::endl;
	} else {
		failCount++;
		Out() << "FAIL " << name << Console::endl;
	}
}


// Records a check of a status: the name, and the status that was expected and the one that came.
void ReportStatus(const char* name, ResultStatus expected, ResultStatus actual) {
	const bool passed = expected == actual;
	Report(name, passed);
	if(!passed) {
		Out() << "  expected " << static_cast<uint32>(expected) << " ";
		PrintStatus(actual);
		Out() << Console::endl;
	}
}


// The error callback of the UART: counts the parity and framing errors, and keeps the last one.
void OnUartError(UartAdapterNRF52::Error errorType) {
	lastUartError = errorType;
	if(errorType == UartAdapterNRF52::Error::Parity) {
		parityErrorCount++;
	}

	if(errorType == UartAdapterNRF52::Error::Frame) {
		frameErrorCount++;
	}
}


uint32 AddressOf(const void *pointer) {
	return static_cast<uint32>(reinterpret_cast<std::uintptr_t>(pointer));
}


bool SameBytes(const uint8 *first, const uint8 *second, uint32 count) {
	for (uint32 index = 0; index < count; index++) {
		if(first[index] != second[index]) {
			return false;
		}
	}

	return true;
}


// Waits until the state of an asynchronous transfer leaves busy, up to timeoutMs. The UARTE interrupt completes the transfer.
template <typename StateGetter>
bool WaitWhileBusy(StateGetter getState, uint32 timeoutMs) {
	const uint32 startTick = System::GetTick32();
	while (getState() == ResultStatus::busy) {
		if(Ticks::Exceeded(System::GetTick32(), startTick, timeoutMs)) {
			return false;
		}
	}

	return true;
}


// One bit of the bit-banged frame: the pin pulled to the level for one bit time, counted with the DWT cycle counter. The level comes from
// the pin's pull resistor, not from its output driver. While PSEL.RXD selects the pin, a GPIO output on it does not reach the receiver:
// on the board the UARTE saw no byte (EVENTS_RXDRDY stayed 0) while the GPIO drove the frame. The pull resistor does reach it.
void DriveBit(uint32 pinNumber, bool level, uint32 cyclesPerBit) {
	NRF_GPIO_Type *port = pinNumber < 32U ? NRF_P0 : NRF_P1;
	const uint32 pull = level ? GPIO_PIN_CNF_PULL_Pullup : GPIO_PIN_CNF_PULL_Pulldown;
	port->PIN_CNF[pinNumber % 32U] = (GPIO_PIN_CNF_DIR_Input << GPIO_PIN_CNF_DIR_Pos) | (GPIO_PIN_CNF_INPUT_Connect << GPIO_PIN_CNF_INPUT_Pos) |
		(pull << GPIO_PIN_CNF_PULL_Pos);

	const uint32 startCycle = DWT->CYCCNT;
	while (DWT->CYCCNT - startCycle < cyclesPerBit) {
	}
}


// Drives a UART frame onto the loopback pin, bit by bit: a start bit low, eight data bits from the least significant, an optional parity
// bit, and the stop bit at stopLevel. The line is left high.
void SendFrame(uint8 value, bool withParity, bool parityLevel, bool stopLevel) {
	const uint32 cyclesPerBit = SystemCoreClock / bitBangBaud;

	DriveBit(uartPin, false, cyclesPerBit);
	for (uint32 bit = 0; bit < 8; bit++) {
		DriveBit(uartPin, ((value >> bit) & 1U) != 0, cyclesPerBit);
	}

	if(withParity) {
		DriveBit(uartPin, parityLevel, cyclesPerBit);
	}

	DriveBit(uartPin, stopLevel, cyclesPerBit);
	DriveBit(uartPin, true, cyclesPerBit);
}


// Pulls the loopback pin high for the bit-banged frames, and holds it there for a few frame times, so the receiver starts on an idle line.
void PrepareBitBangPin() {
	NRF_P0->PIN_CNF[uartPin] = (GPIO_PIN_CNF_DIR_Input << GPIO_PIN_CNF_DIR_Pos) | (GPIO_PIN_CNF_INPUT_Connect << GPIO_PIN_CNF_INPUT_Pos) |
		(GPIO_PIN_CNF_PULL_Pullup << GPIO_PIN_CNF_PULL_Pos);
	System::DelayMs(idleLineMs);
}


// The UART tests at one baud rate: a timeout with nothing received, a blocking write into an armed asynchronous read, and an asynchronous
// write and read. Each check is named with the baud rate.
void RunUartAtBaud(uint32 baudRate, const char* baudName) {
	UartAdapterNRF52::Parameters parameters;
	parameters.baudRate = baudRate;
	parameters.mode = UartAdapterNRF52::Mode::TxRx;
	ReportStatus(baudName, ResultStatus::ok, uart.SetParameters(parameters));
	uart.SetTimeout(uartTimeoutMs);

	// Nothing is sent, so the blocking read ends on its timeout.
	uint8 single = 0;
	ReportStatus("uart blocking read times out with nothing received", ResultStatus::timeout, uart.ReadArray(&single, 1));

	// The receive is armed first, the blocking write sends from flash (the bounce path), and the armed read gets the same bytes.
	for (uint32 index = 0; index < loopbackBytes; index++) {
		uartReceive[index] = 0;
	}

	ReportStatus("uart armed read starts", ResultStatus::ok, uart.ReadArrayAsync(uartReceive.data(), loopbackBytes));
	ReportStatus("uart blocking write from flash", ResultStatus::ok, uart.WriteArray(flashPattern.data(), loopbackBytes));
	Report("uart armed read completes", WaitWhileBusy([]() { return uart.GetRxState(); }, uartWaitMs));
	Report("uart blocking write loops back", SameBytes(uartReceive.data(), flashPattern.data(), loopbackBytes));

	// Both directions asynchronous: the transmit and the receive complete in the interrupt.
	for (uint32 index = 0; index < loopbackBytes; index++) {
		uartTransmit[index] = static_cast<uint8>(index + 0x40U);
		uartReceive[index] = 0;
	}

	ReportStatus("uart async read starts", ResultStatus::ok, uart.ReadArrayAsync(uartReceive.data(), loopbackBytes));
	ReportStatus("uart async write starts", ResultStatus::ok, uart.WriteArrayAsync(uartTransmit.data(), loopbackBytes));
	Report("uart async write completes", WaitWhileBusy([]() { return uart.GetTxState(); }, uartWaitMs));
	Report("uart async read completes", WaitWhileBusy([]() { return uart.GetRxState(); }, uartWaitMs));
	Report("uart async write loops back", SameBytes(uartReceive.data(), uartTransmit.data(), loopbackBytes));
}


// The framing and parity tests, each read by an armed asynchronous read. A byte with a bad parity bit is stored and completes the read.
// A byte with a low stop bit is not stored, and the receive goes on: the read completes with the good frame sent after it. Nordic
// documents this for the UARTE of the nRF52832 ("Error conditions", https://docs.nordicsemi.com/r/bundle/ps_nrf52832/page/uarte.html),
// and the board shows the same on the nRF52840.
void RunUartErrors() {
	UartAdapterNRF52::Parameters parameters;
	parameters.baudRate = bitBangBaud;
	parameters.mode = UartAdapterNRF52::Mode::Rx;
	parameters.parity = UartAdapterNRF52::Parity::Even;
	ReportStatus("uart even parity set up", ResultStatus::ok, uart.SetParameters(parameters));

	// Value 0x01 has one bit set, so the even parity bit is 1; the frame sends 0, which is a parity error.
	uint8 received = 0;
	uint32 before = parityErrorCount;
	PrepareBitBangPin();
	ReportStatus("uart parity frame armed", ResultStatus::ok, uart.ReadArrayAsync(&received, 1));
	SendFrame(0x01U, true, false, true);
	Report("uart parity frame completes", WaitWhileBusy([]() { return uart.GetRxState(); }, uartWaitMs));
	Report("uart parity error reported", parityErrorCount == before + 1);
	Report("uart parity frame byte stored", received == 0x01U);

	parameters.parity = UartAdapterNRF52::Parity::None;
	ReportStatus("uart no parity set up", ResultStatus::ok, uart.SetParameters(parameters));

	// The first frame's stop bit is sent low, which is a framing error; the second frame is good.
	received = 0;
	before = frameErrorCount;
	PrepareBitBangPin();
	ReportStatus("uart framing frame armed", ResultStatus::ok, uart.ReadArrayAsync(&received, 1));
	SendFrame(0x00U, false, false, false);
	SendFrame(goodFrameValue, false, false, true);
	Report("uart read completes with the frame after the framing error", WaitWhileBusy([]() { return uart.GetRxState(); }, uartWaitMs));
	Report("uart framing error reported", frameErrorCount == before + 1);
	Report("uart byte with the framing error not stored", received == goodFrameValue);
}


// The UART refusals: an option the hardware does not have, and a baud rate the register does not offer. A refused call keeps the
// parameters of the last good one.
void RunUartRefusals() {
	UartAdapterNRF52::Parameters parameters;
	parameters.baudRate = bitBangBaud;
	parameters.mode = UartAdapterNRF52::Mode::TxRx;

	parameters.parity = UartAdapterNRF52::Parity::Odd;
	ReportStatus("uart odd parity refused", ResultStatus::notSupported, uart.SetParameters(parameters));

	parameters.parity = UartAdapterNRF52::Parity::None;
	parameters.dataBits = UartAdapterNRF52::DataBits::B7;
	ReportStatus("uart seven data bits refused", ResultStatus::notSupported, uart.SetParameters(parameters));

	parameters.dataBits = UartAdapterNRF52::DataBits::B8;
	parameters.baudRate = 1234U;
	ReportStatus("uart baud rate not in the register refused", ResultStatus::invalidParameter, uart.SetParameters(parameters));

	parameters.baudRate = bitBangBaud;
	ReportStatus("uart good parameters after refusals", ResultStatus::ok, uart.SetParameters(parameters));
}


// Sets the slave's pins as the master's (a pull-up, the S0D1 drive, the input buffer connected), then the TWIS1 registers.
void SetupSlave() {
	const uint32 pins[2] = { slaveSclPin, slaveSdaPin };
	for (uint32 pin : pins) {
		NRF_GPIO_Type *port = pin < 32U ? NRF_P0 : NRF_P1;
		port->PIN_CNF[pin % 32U] = (GPIO_PIN_CNF_DIR_Input << GPIO_PIN_CNF_DIR_Pos) |
			(GPIO_PIN_CNF_INPUT_Connect << GPIO_PIN_CNF_INPUT_Pos) |
			(GPIO_PIN_CNF_PULL_Pullup << GPIO_PIN_CNF_PULL_Pos) |
			(GPIO_PIN_CNF_DRIVE_S0D1 << GPIO_PIN_CNF_DRIVE_Pos);
	}

	NRF_TWIS_Type *slave = NRF_TWIS1;
	slave->ENABLE = TWIS_ENABLE_ENABLE_Disabled;
	slave->PSEL.SCL = slaveSclPin;
	slave->PSEL.SDA = slaveSdaPin;
	slave->ADDRESS[0] = slaveAddress;
	slave->CONFIG = TWIS_CONFIG_ADDRESS0_Enabled << TWIS_CONFIG_ADDRESS0_Pos;
	slave->ORC = 0xFFU;
	slave->INTENSET = TWIS_INTENSET_WRITE_Msk | TWIS_INTENSET_READ_Msk | TWIS_INTENSET_STOPPED_Msk | TWIS_INTENSET_ERROR_Msk;
	slave->ENABLE = TWIS_ENABLE_ENABLE_Enabled;
	NVIC_EnableIRQ(SPI1_SPIM1_SPIS1_TWI1_TWIM1_TWIS1_IRQn);
}


// Clears the slave's record before a master transfer.
void ResetSlaveRecord() {
	slaveStopped = false;
	slaveReceivedCount = 0;
	slaveSentCount = 0;
	slaveErrorSource = 0;
}


// Waits until the slave has seen the stop of the transfer, up to the I2C timeout. The slave interrupt runs during the master's wait.
bool WaitForSlaveStop() {
	const uint32 startTick = System::GetTick32();
	while (!slaveStopped) {
		if(Ticks::Exceeded(System::GetTick32(), startTick, i2cWaitMs)) {
			return false;
		}
	}

	return true;
}


// Fills the master's transmit pattern: count bytes from the seed.
void FillMasterPattern(uint32 count, uint8 seed) {
	for (uint32 index = 0; index < count; index++) {
		masterTransmit[index] = static_cast<uint8>(seed + index);
	}
}


// Fills the slave's transmit pattern, and sets the count it sends.
void FillSlavePattern(uint32 count, uint8 seed) {
	for (uint32 index = 0; index < count; index++) {
		slaveTransmit[index] = static_cast<uint8>(seed + index);
	}

	slaveTransmitCount = count;
}


// The I2C transfers at one speed: a write, a read with a repeated start, and a 255-byte write and read. The public calls always send the
// register address, so a read without one is not part of the test. Each transfer checks the status, the bytes the slave saw, and the bytes
// the master got.
void RunI2cAtSpeed(I2cAdapterNRF52::Speed speed, const char* speedName) {
	I2cAdapterNRF52::Parameters parameters;
	parameters.speed = speed;
	parameters.mode = I2cAdapterNRF52::Mode::Master;
	ReportStatus(speedName, ResultStatus::ok, i2c.SetParameters(parameters));
	i2c.SetTimeout(i2cWaitMs);

	// A write: the register address (one byte) and four data bytes. The slave's buffer holds the address first.
	FillMasterPattern(shortBytes, 0xA0U);
	ResetSlaveRecord();
	ReportStatus("i2c write", ResultStatus::ok, i2c.WriteArray(slaveAddress, registerAddress, masterTransmit.data(), shortBytes));
	Report("i2c write stop seen by slave", WaitForSlaveStop());
	Report("i2c write bytes seen by slave", slaveReceivedCount == shortBytes + 1 && slaveReceive[0] == registerAddress &&
		SameBytes(&slaveReceive[1], masterTransmit.data(), shortBytes));

	// A read with the register address: the address is written, then the read follows after a repeated start.
	FillSlavePattern(shortBytes, 0x30U);
	ResetSlaveRecord();
	for (uint32 index = 0; index < shortBytes; index++) {
		masterReceive[index] = 0;
	}

	ReportStatus("i2c read with repeated start", ResultStatus::ok, i2c.ReadArray(slaveAddress, registerAddress, masterReceive.data(), shortBytes));
	Report("i2c read with repeated start stop seen", WaitForSlaveStop());
	Report("i2c read with repeated start bytes", SameBytes(masterReceive.data(), slaveTransmit, shortBytes) &&
		slaveReceivedCount == 1 && slaveReceive[0] == registerAddress);

	// A 255-byte write and read.
	FillMasterPattern(longTransferBytes, 0x11U);
	ResetSlaveRecord();
	ReportStatus("i2c 255-byte write", ResultStatus::ok, i2c.WriteArray(slaveAddress, registerAddress, masterTransmit.data(), longTransferBytes));
	Report("i2c 255-byte write stop seen", WaitForSlaveStop());
	Report("i2c 255-byte write bytes seen by slave", slaveReceivedCount == longTransferBytes + 1 &&
		SameBytes(&slaveReceive[1], masterTransmit.data(), longTransferBytes));

	FillSlavePattern(longTransferBytes, 0x55U);
	ResetSlaveRecord();
	for (uint32 index = 0; index < longTransferBytes; index++) {
		masterReceive[index] = 0;
	}

	ReportStatus("i2c 255-byte read", ResultStatus::ok, i2c.ReadArray(slaveAddress, registerAddress, masterReceive.data(), longTransferBytes));
	Report("i2c 255-byte read stop seen", WaitForSlaveStop());
	Report("i2c 255-byte read bytes", SameBytes(masterReceive.data(), slaveTransmit, longTransferBytes));
}


// The I2C checks that need no slave: a probe of the slave's address answers, a probe of an absent address does not, and an absent
// address's write is not acknowledged.
void RunI2cProbes() {
	I2cAdapterNRF52::Parameters parameters;
	parameters.speed = I2cAdapterNRF52::Speed::Standard;
	ReportStatus("i2c master set up for probes", ResultStatus::ok, i2c.SetParameters(parameters));
	i2c.SetTimeout(i2cWaitMs);

	ResetSlaveRecord();
	ReportStatus("i2c probe of the slave address", ResultStatus::ok, i2c.CheckDevice(slaveAddress, 1));
	Report("i2c probe seen by slave", WaitForSlaveStop());

	ResultStatus absent = i2c.CheckDevice(0x51U, 1);
	ReportStatus("i2c probe of an absent address is not acknowledged", ResultStatus::nack, absent);

	FillMasterPattern(shortBytes, 0x01U);
	ReportStatus("i2c write to an absent address is not acknowledged", ResultStatus::nack,
		i2c.WriteArray(0x51U, registerAddress, masterTransmit.data(), shortBytes));
}


// The I2C refusals: slave mode, 10-bit addressing, and a clock the register does not offer.
void RunI2cRefusals() {
	I2cAdapterNRF52::Parameters parameters;
	parameters.speed = I2cAdapterNRF52::Speed::Standard;

	parameters.mode = I2cAdapterNRF52::Mode::Slave;
	ReportStatus("i2c slave mode refused", ResultStatus::notSupported, i2c.SetParameters(parameters));
	parameters.mode = I2cAdapterNRF52::Mode::Master;

	parameters.addressingMode = I2cAdapterNRF52::AddressingMode::B10;
	ReportStatus("i2c 10-bit addressing refused", ResultStatus::notSupported, i2c.SetParameters(parameters));
	parameters.addressingMode = I2cAdapterNRF52::AddressingMode::B7;

	parameters.speed = I2cAdapterNRF52::Speed::FastPlus;
	ReportStatus("i2c 1 MHz clock refused", ResultStatus::notSupported, i2c.SetParameters(parameters));

	parameters.speed = I2cAdapterNRF52::Speed::Standard;
	ReportStatus("i2c good parameters after refusals", ResultStatus::ok, i2c.SetParameters(parameters));
}


}


// The slave's interrupt on TWIS1: answers a write by preparing the receive buffer, a read by preparing the transmit buffer, and records
// the count at the stop.
void ServeSlave() {
	NRF_TWIS_Type *slave = NRF_TWIS1;

	if(slave->EVENTS_WRITE != 0) {
		slave->EVENTS_WRITE = 0;
		slave->RXD.PTR = AddressOf(slaveReceive);
		slave->RXD.MAXCNT = slaveBufferBytes;
		slave->TASKS_PREPARERX = TWIS_TASKS_PREPARERX_TASKS_PREPARERX_Trigger;
	}

	if(slave->EVENTS_READ != 0) {
		slave->EVENTS_READ = 0;
		slave->TXD.PTR = AddressOf(slaveTransmit);
		slave->TXD.MAXCNT = slaveTransmitCount;
		slave->TASKS_PREPARETX = TWIS_TASKS_PREPARETX_TASKS_PREPARETX_Trigger;
	}

	if(slave->EVENTS_STOPPED != 0) {
		slave->EVENTS_STOPPED = 0;
		slaveReceivedCount = slave->RXD.AMOUNT;
		slaveSentCount = slave->TXD.AMOUNT;
		slaveStopped = true;
	}

	if(slave->EVENTS_ERROR != 0) {
		slave->EVENTS_ERROR = 0;
		slaveErrorSource = slaveErrorSource | slave->ERRORSRC;
		slave->ERRORSRC = slave->ERRORSRC;
	}
}


void Run() {
	rtt.Start();
	System::SetWriteHandler([](const char* text, size_t length) {
		rtt.Write(text, length);
	});
	System::SetReadHandler([]() -> int {
		return rtt.Read();
	});

	// The cycle counter times the bit-banged frames.
	CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
	DWT->CYCCNT = 0;
	DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

	Out() << "nRF52840 UART and I2C self-test" << Console::endl;

	// The asynchronous transfers complete in the UARTE interrupt, whose NVIC line the board enables (nrf52840.h line 87).
	NVIC_EnableIRQ(UART0_UARTE0_IRQn);
	uart.SetOnError(OnUartError);
	RunUartRefusals();
	RunUartAtBaud(9600U, "uart 9600 baud set up");
	RunUartAtBaud(115200U, "uart 115200 baud set up");
	RunUartAtBaud(1000000U, "uart 1 Mbaud set up");
	RunUartErrors();

	SetupSlave();
	RunI2cRefusals();
	RunI2cProbes();
	RunI2cAtSpeed(I2cAdapterNRF52::Speed::Standard, "i2c 100 kHz set up");
	RunI2cAtSpeed(I2cAdapterNRF52::Speed::Fast, "i2c 400 kHz set up");

	Out() << "summary: " << passCount << " passed, " << failCount << " failed" << Console::endl;
}


}


// The vector of the UARTE, which the startup names UARTE0_UART0_IRQHandler (startup file line 95). It is the handler of the UART test.
extern "C" void UARTE0_UART0_IRQHandler(void) {
	DemoUartI2cTest::uart.IrqHandler();
}


// The vector of the TWIS1 instance, which the startup names SPI1_SPIM1_SPIS1_TWI1_TWIM1_TWIS1_IRQHandler (nrfx
// bsp/stable/mdk/nrf52/nrf52840/gcc_startup_nrf52840.S line 97). Any other name is not linked to the vector and never runs.
extern "C" void SPI1_SPIM1_SPIS1_TWI1_TWIM1_TWIS1_IRQHandler(void) {
	DemoUartI2cTest::ServeSlave();
}
