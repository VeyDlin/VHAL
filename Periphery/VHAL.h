#pragma once
#include <VHALConfig.h>
#include <System/System.h>


#if defined(VHAL_STM32)
    #include <Adapter/Port/STM32/Platform.h>
	#include <Adapter/Port/STM32/Adapter.h>
#elif defined(VHAL_ENS)
    #include <Adapter/Port/ENS/Platform.h>
	#include <Adapter/Port/ENS/Adapter.h>
#elif defined(VHAL_NORDIC)
    #include <Adapter/Port/Nordic/Platform.h>
	#include <Adapter/Port/Nordic/Adapter.h>
#elif defined(VHAL_ESP32)
    #include <Adapter/Port/ESP32/Platform.h>
	#include <Adapter/Port/ESP32/Adapter.h>
#elif defined(VHAL_ZEPHYR)
    #include <Adapter/Port/Zephyr/Platform.h>
	#include <Adapter/Port/Zephyr/Adapter.h>
#else
	#error "VHAL: Define VHAL_STM32, VHAL_ENS, VHAL_NORDIC, VHAL_ESP32, or VHAL_ZEPHYR in your VHALConfig.h"
#endif


#if defined(VHAL_RTOS)
	#include <OS/Port/Wrapper.h>
	#include <OS/Adapter.h>
#endif


#ifdef VHAL_SYSTEM_CONSOLE
	#include <Utilities/Console/Console.h>
#endif