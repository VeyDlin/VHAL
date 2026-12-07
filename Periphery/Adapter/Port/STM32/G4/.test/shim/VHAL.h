#pragma once
// Desktop stand-in for the VHAL umbrella header, for the G0 and G4 host tests. The tick and the critical sections come from the
// F4 shim (SimTick.h), which the CMake include list adds. The family tests include the register model of the peripheral
// (Stm32G4I2cSim.h) before the adapter.
#include <SimTick.h>
#include <functional>


inline Callback::Function<bool(uint32 delay)> System::rtosDelayMsHandle = nullptr;
