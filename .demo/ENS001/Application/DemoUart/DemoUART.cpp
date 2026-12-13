#include "DemoUART.h"


namespace DemoUart {

void Run() {
	// Configure GPIO2 (RX) and GPIO3 (TX) as UART0 alternate function
	AGpio::AlternateInit({
		.port = CMSDK_GPIO,
		.pin = Pin::Uart0Rx,
		.alternate = Pin::Uart0Alt,
		.pull = AGpio::Pull::Up
	});

	AGpio::AlternateInit({
		.port = CMSDK_GPIO,
		.pin = Pin::Uart0Tx,
		.alternate = Pin::Uart0Alt
	});

	// Configure UART0: 115200 8N1
	Bsp::uart0.SetParameters({
		.baudRate = 115200,
		.stopBits = AUart::StopBits::B1,
		.parity = AUart::Parity::None,
		.mode = AUart::Mode::TxRx
	});

	NVIC_EnableIRQ(UART0_IRQn);

	// Send greeting
	Bsp::uart0.WriteString("ENS001 UART Echo Demo\r\n");

	// Echo loop (polling)
	while (true) {
		uint8 byte = 0;
		if (Bsp::uart0.ReadArray(&byte) == ResultStatus::ok) {
			Bsp::uart0.Write(byte);
		}
	}
}

}
