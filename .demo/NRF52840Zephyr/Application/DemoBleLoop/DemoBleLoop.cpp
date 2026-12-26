#include <DemoBleLoop/DemoBleLoop.h>
#include <BleLoopBoard.h>
#include <BleLoopCentral.h>
#include <BleLoopPeripheral.h>
#include <VHAL.h>


namespace DemoBleLoop {
namespace {


#ifdef CONFIG_BT_SMP
// The port encrypts a link once the peer has paired. Without the security manager the port refuses an encrypted characteristic.
constexpr bool canEncrypt = true;
#else
constexpr bool canEncrypt = false;
#endif


}


void BleLoopThread::Execute() {
#ifdef CONFIG_VHAL_DEMO_BLE_LOOP_CENTRAL
	static ABle ble;
	static BleLoop::Central central(ble, System::console, BleLoop::Timeouts());
	central.Run(*this);
#else
	static ABle ble;
	static BleLoop::Peripheral peripheral(ble, System::console, canEncrypt);
	peripheral.Serve(*this);
#endif
}


}


namespace BleLoopBoard {


uint32 NowMs() {
	return System::GetTick32();
}


Result<uint32> FreeHeapBytes() {
	return ResultStatus::notSupported;
}


}
