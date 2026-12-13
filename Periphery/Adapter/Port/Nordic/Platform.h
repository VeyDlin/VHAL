#pragma once


// The nRF52840 has one Cortex-M4 core. Its MDK (nrf.h) brings in the device header for the NRF52840_XXAA macro and the CMSIS core.
#define VHAL_SINGLE_CORE


#if defined(VHAL_NORDIC)

	#if defined(VHAL_NORDIC_NRF52)
		#include "nrf.h"
		#include "core_cm4.h"
	#else
		#error "VHAL: Define VHAL_NORDIC_NRF52 for the nRF52 series of the Nordic port"
	#endif

#endif
