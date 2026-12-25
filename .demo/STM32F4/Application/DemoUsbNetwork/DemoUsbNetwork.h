#pragma once


namespace DemoUsbNetwork {
	// Starts the TCP/IP demo of the STM32F411 and the FreeRTOS scheduler. The caller has run BSP::Init(). It does not return. The order of the
	// start: the identity, the address and the DHCP server; the runner, whose service handler the NCM function takes before it is configured;
	// the USB device; the threads; then the scheduler.
	void Run();
}
