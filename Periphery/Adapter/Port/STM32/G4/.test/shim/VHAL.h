#pragma once
// Desktop stand-in for the VHAL umbrella header, for the G0 and G4 host tests. The tick, the critical sections and the RTOS delay hook
// come through SimTick.h, which the CMake include list adds. The family tests include the register model of the peripheral
// (Stm32G4I2cSim.h) before the adapter.
#include <SimTick.h>
#include <functional>
