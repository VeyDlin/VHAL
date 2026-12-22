#pragma once
// Desktop stand-in for the VHAL umbrella header, for the F4 host tests. The System functions the models share (the tick, the delays,
// the critical sections, the abort paths, the RTOS delay hook) come from the shim the USB host tests use, so one definition serves
// both labels. Each test includes the register model of its peripheral (Stm32F4I2cSim.h, Stm32F4SpiSim.h) before the adapter.
#include <SimTick.h>
#include <functional>
