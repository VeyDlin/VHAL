#pragma once
// The umbrella header of the size programs. A size program has no port: it needs the System declarations, and the single-core barrier of the
// rings (RingIndexes.h), since these programs run on one core with no barrier. The rings of the interface are callerLocked, so no critical
// section is taken by the measured code, and the System functions that the rings name are not called from it.
#define VHAL_SINGLE_CORE
#include <System/System.h>
