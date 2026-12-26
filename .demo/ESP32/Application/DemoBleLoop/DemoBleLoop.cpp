#include <DemoBleLoop/DemoBleLoop.h>
#include <Bsp.h>
#include <BleLoopBoard.h>
#include <BleLoopCentral.h>
#include <BleLoopPeripheral.h>
#include <Adapter/Port/ESP32/Common/BleAdapterESP.h>
#include <esp_system.h>


namespace DemoBleLoop {


// The port of this chip encrypts a link once the peer has paired, so the protected case runs on the peripheral.
constexpr bool canEncrypt = true;


void Run(const OS::IThread& self) {
	// The console goes to UART0, as in the other demos.
	Bsp::consoleSerial.SetParameters({ .baudRate = 115200 });
	System::SetWriteHandler([](const char* text, size_t length) {
		Bsp::consoleSerial.WriteArray(reinterpret_cast<const uint8*>(text), static_cast<uint32>(length));
	});

#if defined(CONFIG_VHAL_DEMO_BLE_LOOP_CENTRAL)
	static ABle ble;
	static BleLoop::Central central(ble, System::console, BleLoop::Timeouts());
	central.Run(self);
#else
	static ABle ble;
	static BleLoop::Peripheral peripheral(ble, System::console, canEncrypt);
	peripheral.Serve(self);
#endif
}


}


namespace BleLoopBoard {


uint32 NowMs() {
	return System::GetTick32();
}


Result<uint32> FreeHeapBytes() {
	return static_cast<uint32>(esp_get_free_heap_size());
}


}
