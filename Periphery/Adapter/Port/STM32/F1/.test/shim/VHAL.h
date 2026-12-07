#pragma once
// Desktop stand-in for the VHAL umbrella header, for the F1 host tests. The System functions the models share (the tick, the
// critical sections, the abort paths) come from the shim the USB host tests use, so one definition serves every label. This file
// adds the RTOS delay hook. Each test includes the register model of its peripheral before the adapter.
#include <SimTick.h>
#include <functional>


inline Callback::Function<bool(uint32 delay)> System::rtosDelayMsHandle = nullptr;
