#pragma once
#include <Adapter/Port/STM32/F1/UARTAdapterF1.h>
#include <Utilities/Console/Print.h>
#include <Utilities/DataTypes.h>
#include <cstddef>


namespace DemoUartConsole {
	// Text to the USART1 console, with the formatting of the console (Print). Each call sends its text before it returns, with the
	// blocking transfer of the USART: at 115200 baud a 200-byte reply takes about 17 ms, which the demo's main loop allows.
	class UartPrint : public Print {
	private:
		AUART& serial;
		uint32 dropped = 0;


	public:
		explicit UartPrint(AUART& consoleSerial)
			: serial(consoleSerial) {
		}


		// Bytes of text that a failed transfer did not send, since start.
		uint32 GetDropped() const {
			return dropped;
		}


		// Defined in UartPrint.cpp, so the USART call sites stay out of every print call.
		void WriteRaw(const char* data, size_t size) override;
	};
}
