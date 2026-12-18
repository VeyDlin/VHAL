#include <DemoI2cSlave/DemoI2cSlave.h>
#include <Bsp.h>
#include <Adapter/Port/Nordic/NRF52/I2cSlaveAdapterNRF52.h>
#include <Protocols/I2cRegister/I2cRegisterView.h>
#include <array>
#include <cstddef>


// The pins of the slave, as pin numbers (port * 32 + pin): the same I2C pins as the UART and I2C self-test (DemoUartI2cTest.cpp). The forbidden
// pins are not used: P0.02, P1.11, P1.13, P1.15 (the flash), P0.13 (the rail), P0.18 (reset), P0.09 and P0.10 (NFC), and the USB pins.
//
// The instance is TWIS1. Its register block and interrupt line are shared with TWIM1, SPIM1 and SPIS1 (MDK nrf52840.h, IRQ 4), and no
// demo uses any of them: SPIM3 is the flash of the NOR and ring store demos, TWIM0 is the master of the UART and I2C self-test, and TWIS0
// shares its block with TWIM0. So TWIS1 is the instance whose siblings are free. The UART and I2C self-test also runs TWIS1 for its own
// slave, but it is a separate image.
namespace DemoI2cSlave {
namespace {


constexpr uint32 slaveSclPin = 17U;
constexpr uint32 slaveSdaPin = 20U;

// The 7-bit address of the slave, the same as the UART and I2C self-test's slave.
constexpr uint8 slaveAddress = 0x50U;

// The period of the poll of the register view, in milliseconds.
constexpr uint32 pollPeriodMs = 1U;

// The sizes of the buffers: the address byte and the largest value of the map (four bytes) fit in a receive buffer of 16 bytes.
constexpr std::size_t receiveBytes = 16U;
constexpr std::size_t transmitBytes = 16U;


// The registers of the demo: a flag at 0x00, a level at 0x01 and a four-byte block at 0x10.
enum class Register : uint16 {
	flag = 1,
	level = 2,
	block = 3
};


uint8 flagValue = 0x11;
uint16 levelValue = 0x2233;
std::array<uint8, 4> blockValue{ 0xA0, 0xA1, 0xA2, 0xA3 };


using Registers = RegisterMap<+[] {
	return RegisterMapBuilder()
		.Entry<Register::flag>(Variable(&flagValue)).I2c(0x00)
		.Entry<Register::level>(Variable(&levelValue)).I2c(0x01)
		.Entry<Register::block>(Variable(&blockValue)).I2c(0x10);
}>;


// The slave and its view. They are globals, because the interrupt handler of the TWIS1 vector calls the slave.
I2cSlaveAdapterNRF52 slave(NRF_TWIS1, I2cSlaveAdapterNRF52::Pins{ .scl = slaveSclPin, .sda = slaveSdaPin });
I2cRegisterView<Registers, I2cSlaveAdapterNRF52> view(slave);

// The buffers the TWIS1 writes and reads. They are in RAM, which EasyDMA needs.
alignas(4) std::array<uint8, receiveBytes> receiveBuffer{};
alignas(4) std::array<uint8, transmitBytes> transmitBuffer{};


}


// Sets up the slave and serves the register map. The parameters are the slave mode and the address; the rest is the default, which is
// seven-bit addressing with the clock stretching of the TWIS. A refused set-up stops the board in a loop, as Application does.
void Run() {
	I2cSlaveAdapterNRF52::Parameters parameters;
	parameters.mode = I2cSlaveAdapterNRF52::Mode::Slave;
	parameters.slaveAddress = slaveAddress;

	if(slave.SetParameters(parameters) != ResultStatus::ok) {
		while (true) {}
	}

	if(slave.SetSlaveBuffers(receiveBuffer, transmitBuffer) != ResultStatus::ok) {
		while (true) {}
	}

	// The line is enabled before the slave listens, so an event of the first transfer is served.
	NVIC_EnableIRQ(SPI1_SPIM1_SPIS1_TWI1_TWIM1_TWIS1_IRQn);

	if(view.Start() != ResultStatus::ok) {
		while (true) {}
	}

	// The view commits a write and releases a held address match in Process. The loop only polls it.
	while (true) {
		view.Process();
		System::DelayMs(pollPeriodMs);
	}
}


}


#if defined(VHAL_I2C_SLAVE)
// The vector of the TWIS1 instance, which the startup names SPI1_SPIM1_SPIS1_TWI1_TWIM1_TWIS1_IRQHandler (gcc_startup_nrf52840.S line 97,
// and the IRQ list at line 420). The error handler runs first, so an overflow is reported before the STOPPED that ends its transfer.
// Each handler reads only its own events. The handler is defined only in this image: the UART and I2C self-test defines the same vector
// for its own slave, and the two must not both be in one image.
extern "C" void SPI1_SPIM1_SPIS1_TWI1_TWIM1_TWIS1_IRQHandler(void) {
	DemoI2cSlave::slave.IrqErrorHandler();
	DemoI2cSlave::slave.IrqEventHandler();
}
#endif
