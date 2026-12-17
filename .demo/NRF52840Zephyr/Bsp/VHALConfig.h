#pragma once

// The Zephyr port: System and the console run on the kernel. The application never defines VHAL_RUNTIME or
// VHAL_SYSTEM_CONSOLE_RUNTIME, because Zephyr owns the C runtime.
#define VHAL_ZEPHYR
#define VHAL_SYSTEM_CONSOLE

// The OS layer, on the Zephyr kernel. The demo uses threads and sleeps only, so no optional OS primitive is enabled.
#define VHAL_RTOS
#define VHAL_RTOS_ZEPHYR
