#pragma once
#include <VHALConfig.h>

#if defined(VHAL_RTOS_FREERTOS)
	#include <OS/Port/FreeRTOS/Wrapper.h>
#elif defined(VHAL_RTOS_ZEPHYR)
	#include <OS/Port/Zephyr/Wrapper.h>
#else
	#error "VHAL: Define VHAL_RTOS_FREERTOS or VHAL_RTOS_ZEPHYR in your VHALConfig.h"
#endif
