#include <DemoUartConsole/Console/UartPrint.h>


namespace DemoUartConsole {
	void UartPrint::WriteRaw(const char* data, size_t size) {
		const uint8* bytes = reinterpret_cast<const uint8*>(data);
		if (serial.WriteArray(bytes, static_cast<uint32>(size)) != ResultStatus::ok) {
			dropped = dropped + static_cast<uint32>(size);
		}
	}
}
