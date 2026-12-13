#pragma once
#include "Platform.h"


// ==================== nRF52 ====================
#if defined(VHAL_NORDIC_NRF52)

	#include <Adapter/Port/Nordic/NRF52/GpioAdapterNRF52.h>

	#ifdef VHAL_NORDIC_NRF52_SPI
		#include <Adapter/Port/Nordic/NRF52/SpiAdapterNRF52.h>
	#endif

#endif
