#pragma once
// Desktop stand-in for the VHAL umbrella header, for the F1 host tests. The System functions the models share (the critical
// sections and the abort path) come from the adapter base shim, so one definition serves every label that uses it.
#include <Adapter/.test/shim/VHAL.h>
