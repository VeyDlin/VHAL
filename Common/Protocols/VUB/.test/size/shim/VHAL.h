#pragma once
// Stand-in for the VHAL umbrella header, for the size programs only. The CompactStreamingProtocol header includes it for System::GetMs,
// and the real one selects a port, which a host or a probe compile does not have.
#include <System/System.h>

// The size programs measure the single-core form of a ring: a probe compile has no port, and the one core is the case the ring's
// compiler-fence form serves.
#define VHAL_SINGLE_CORE
