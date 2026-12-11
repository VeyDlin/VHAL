#pragma once
#include <Adapter/SocketAdapter.h>
#include <Utilities/Memory/IAllocator.h>


// The socket and the allocator of the probes. Both are declared and not defined, so no probe object holds their code.
extern SocketAdapter& probeSocket;
extern Memory::IAllocator& probeMemory;
