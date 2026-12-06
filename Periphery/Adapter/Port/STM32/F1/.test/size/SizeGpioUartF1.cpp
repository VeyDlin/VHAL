// Size probe of the F1 GPIO and UART adapters: one translation unit for the Cortex-M3 of the F103, with the CMSIS headers of the
// part. The probe calls each member of the two adapters, so the code of the port is in the object. The size tool prints its
// text and its data and bss, which is the RAM the adapters take.
#include <VHALConfig.h>
#include <Adapter/Port/STM32/Platform.h>
#include <Adapter/Port/STM32/F1/GPIOAdapterF1.h>
#include <Adapter/Port/STM32/F1/UARTAdapterF1.h>


namespace {


GPIOAdapterF1 gpio(GPIOA, 13);
UARTAdapterF1 uart(USART1);


}


ResultStatus SizeGpioUartF1Probe() {
	ResultStatus status = gpio.SetParameters({ GPIOAdapterF1::Mode::Output, GPIOAdapterF1::Pull::None, GPIOAdapterF1::Speed::Low });
	gpio.Set();
	gpio.Reset();
	gpio.Toggle();
	gpio.SetOnInterrupt([](bool) { });
	gpio.Wait(true);
	status = gpio.SetParameters({ GPIOAdapterF1::Mode::InterruptRising, GPIOAdapterF1::Pull::Up, GPIOAdapterF1::Speed::Low });
	gpio.IrqHandler();

	UARTAdapterF1::Parameters parameters;
	parameters.parity = UARTAdapterF1::Parity::Even;
	status = uart.SetParameters(parameters);
	uint8 byte = 0x55;
	status = uart.WriteArray(&byte, 1);
	status = uart.ReadArray(&byte, 1);
	status = uart.WriteArrayAsync(&byte, 1);
	status = uart.ReadArrayAsync(&byte, 1);
	uart.AbortAll();
	uart.IrqHandler();
	return status;
}
