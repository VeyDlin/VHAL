#pragma once
#include <SimOtgFsController.h>
#include <Adapter/Port/STM32/Common/USBDwc2.h>


// The family that binds the core to the register model. The constants are those of USBDwc2FamilyF4 (USBDeviceAdapterF4.h), and the
// hooks forward to SimOtgFsController::Current(), so the port's accesses reach the model.
struct SimOtgFsFamily {
	static constexpr uint8 EndpointCount = 4;
	static constexpr uint16 FifoWords = 320;
	static constexpr uint16 RxFifoWords = 64;
	// Test hook. When cleared, the peripheral clock reads as off.
	static inline bool clockEnabled = true;


	static bool IsClockEnabled() {
		return clockEnabled;
	}


	static uint32 ReadRegister(uintptr_t address) {
		return SimOtgFsController::Current().ReadRegister(static_cast<uint32>(address - SimOtgFsController::RegisterBase));
	}


	static void WriteRegister(uintptr_t address, uint32 value) {
		SimOtgFsController::Current().WriteRegister(static_cast<uint32>(address - SimOtgFsController::RegisterBase), value);
	}


	static uint32 ReadFifo(uintptr_t address) {
		return SimOtgFsController::Current().ReadFifo(static_cast<uint32>(address - SimOtgFsController::RegisterBase));
	}


	static void WriteFifo(uintptr_t address, uint32 value) {
		SimOtgFsController::Current().WriteFifo(static_cast<uint32>(address - SimOtgFsController::RegisterBase), value);
	}
};


// The port on the register model, for the host tests.
class SimOtgFsAdapter : public USBDwc2<SimOtgFsFamily> {
public:
	SimOtgFsAdapter() : USBDwc2(SimOtgFsController::RegisterBase) { }
};
