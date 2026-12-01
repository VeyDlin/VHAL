#pragma once
// Desktop stand-in for the VHAL umbrella header, for the F4 host tests. The System functions the models share (the tick, the
// critical sections, the abort paths) come from the shim the USB host tests use, so one definition serves both labels. This file
// adds the F4-only pieces: the RTOS delay hook and DelayUs. Each test includes the register model of its peripheral
// (Stm32F4I2cSim.h, Stm32F4SpiSim.h) before the adapter.
#include <SimTick.h>
#include <functional>


inline std::function<bool(uint32 delay)> System::rtosDelayMsHandle = nullptr;


inline void System::DelayUs(uint32) { }
