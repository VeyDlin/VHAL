#pragma once


// The Zephyr port: System and the console run on the kernel. The application never defines VHAL_RUNTIME or
// VHAL_SYSTEM_CONSOLE_RUNTIME, because Zephyr owns the C runtime.
#define VHAL_ZEPHYR
#define VHAL_SYSTEM_CONSOLE
