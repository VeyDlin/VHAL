#pragma once
// Desktop stand-in for the VHAL umbrella header, for the F1 host tests. The System functions the models share (the tick, the
// critical sections, the abort paths, the RTOS delay hook) come from the shim the USB host tests use, so one definition serves every
// label. Each test includes the register model of its peripheral before the adapter.
#include <SimTick.h>
#include <functional>
