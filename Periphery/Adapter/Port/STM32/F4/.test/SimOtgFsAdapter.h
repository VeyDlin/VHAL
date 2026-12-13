#pragma once
#include <SimOtgFsController.h>
#include <Adapter/Port/STM32/Common/UsbDwc2.h>
#include <Adapter/Port/STM32/F4/UsbDwc2F4Limits.h>


// The family that binds the core to the register model. The constants are those of the F4 family (UsbDwc2F4Limits.h, the same
// limits as UsbDwc2FamilyF4 in UsbDeviceAdapterF4.h), and the hooks forward to SimOtgFsController::Current(), so the port's accesses
// reach the model.
struct SimOtgFsFamily {
	static constexpr uint8 EndpointCount = UsbDwc2F4Limits::EndpointCount;
	static constexpr uint16 FifoWords = UsbDwc2F4Limits::FifoWords;
	static constexpr uint16 RxFifoWords = UsbDwc2F4Limits::RxFifoWords;
	// Test hook. When cleared, the peripheral clock reads as off.
	static inline bool clockEnabled = true;
	// Test hooks. ResetPeripheral() counts the resets of the instance, and records whether the soft disconnect was set when the
	// reset came. The model is cleared as the RCC reset clears the core.
	static inline uint32 resetCount = 0;
	static inline bool disconnectedAtReset = false;


	static bool IsClockEnabled() {
		return clockEnabled;
	}


	static void ResetPeripheral() {
		resetCount++;
		disconnectedAtReset = (SimOtgFsController::Current().Peek(SimOtgFsRegister::Dctl) & SimOtgFsBit::DctlSdis) != 0;
		SimOtgFsController::Current().Reset();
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
class SimOtgFsAdapter : public UsbDwc2<SimOtgFsFamily> {
public:
	SimOtgFsAdapter() : UsbDwc2(SimOtgFsController::RegisterBase) { }


	// The destructor of the F4 device adapter, so the host tests see the same rule.
	~SimOtgFsAdapter() {
		if(peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}
};
