#pragma once


namespace DemoUsbNetwork {
	// Starts the TCP/IP demo: the identity, the address and the DHCP server; the runner, whose service handler the NCM function takes before
	// it is configured; the USB device; the threads; then the board's scheduler (Board::StartScheduler()). The caller has run the board's
	// start-up. On a board with a kernel it does not return.
	void Run();
}
