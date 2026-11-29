#pragma once
// Stand-in for the VHAL umbrella header, for the size programs only. The real one selects a port, which a probe compile does not have.
// The System declaration is kept, and each program defines the System functions it reaches.
#include <System/System.h>

// The size programs measure the single-core form of a ring: a probe compile has no port, and the one core is the case the ring's
// compiler-fence form serves.
#define VHAL_SINGLE_CORE
