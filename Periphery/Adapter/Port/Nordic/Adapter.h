#pragma once
#include "Platform.h"


// ==================== nRF52 ====================
#if defined(VHAL_NORDIC_NRF52)

	#include <Adapter/Port/Nordic/NRF52/GPIOAdapterNRF52.h>

	#ifdef VHAL_NORDIC_NRF52_SPI
		#include <Adapter/Port/Nordic/NRF52/SPIAdapterNRF52.h>
	#endif

#endif
