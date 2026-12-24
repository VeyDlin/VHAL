#pragma once
#include <VHALConfig.h>

#if defined(VHAL_RTOS_FREERTOS)
	#include <OS/Port/FreeRTOS/Wrapper.h>
#elif defined(VHAL_RTOS_ZEPHYR)
	#include <OS/Port/Zephyr/Wrapper.h>
#elif defined(VHAL_RTOS_HOST)
	#include <OS/Port/Host/Wrapper.h>
#else
	#error "VHAL: Define VHAL_RTOS_FREERTOS, VHAL_RTOS_ZEPHYR or VHAL_RTOS_HOST in your VHALConfig.h"
#endif
