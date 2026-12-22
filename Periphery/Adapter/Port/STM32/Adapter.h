#pragma once
#include "Platform.h"


// ==================== STM32F1 ====================
#if defined(VHAL_STM32_F1)

	#include <Adapter/Port/STM32/F1/GpioAdapterF1.h>

	#ifdef VHAL_STM32_F1_UART
		#include <Adapter/Port/STM32/F1/UartAdapterF1.h>
	#endif

	#ifdef VHAL_STM32_F1_SPI
		#include <Adapter/Port/STM32/F1/SpiAdapterF1.h>
	#endif

	#ifdef VHAL_STM32_F1_IWDG
		#include <Adapter/Port/STM32/F1/IwdgAdapterF1.h>
	#endif

	#ifdef VHAL_STM32_F1_I2C
		#include <Adapter/Port/STM32/F1/I2cAdapterF1.h>
	#endif

	#ifdef VHAL_STM32_F1_DMA
		#include <Adapter/Port/STM32/F1/DmaAdapterF1.h>
	#endif

	#ifdef VHAL_STM32_F1_POWER
		#include <Adapter/Port/STM32/F1/PowerAdapterF1.h>
	#endif

	#ifdef VHAL_STM32_F1_RTC
		#include <Adapter/Port/STM32/F1/RtcAdapterF1.h>
	#endif

	#ifdef VHAL_STM32_F1_TIM
		#include <Adapter/Port/STM32/F1/TimAdapterF1.h>
	#endif

	#ifdef VHAL_STM32_F1_ADC
		#include <Adapter/Port/STM32/F1/AdcAdapterF1.h>
	#endif

	#if defined(VHAL_STM32_F1_DAC) && defined(DAC)
		#include <Adapter/Port/STM32/F1/DacAdapterF1.h>
	#endif

	#if defined(VHAL_STM32_F1_CAN) && defined(CAN1)
		#include <Adapter/Port/STM32/F1/CanAdapterF1.h>
	#endif

	#if defined(VHAL_STM32_F1_I2S) && defined(SPI_I2S_SUPPORT)
		#include <Adapter/Port/STM32/F1/I2sAdapterF1.h>
	#endif

	#if defined(VHAL_STM32_F1_USB) && defined(USB)
		#include <Adapter/Port/STM32/F1/UsbDeviceAdapterF1.h>
	#endif

	#ifdef VHAL_STM32_F1_FLASH
		#include <Adapter/Port/STM32/F1/FlashAdapterF1.h>
	#endif


// ==================== STM32F4 ====================
#elif defined(VHAL_STM32_F4)

	#include <Adapter/Port/STM32/F4/GpioAdapterF4.h>

	#ifdef VHAL_STM32_F4_UART
		#include <Adapter/Port/STM32/F4/UartAdapterF4.h>
	#endif

	#ifdef VHAL_STM32_F4_SPI
		#include <Adapter/Port/STM32/F4/SpiAdapterF4.h>
	#endif

	#ifdef VHAL_STM32_F4_I2C
		#include <Adapter/Port/STM32/F4/I2cAdapterF4.h>
	#endif

	#ifdef VHAL_STM32_F4_TIM
		#include <Adapter/Port/STM32/F4/TimAdapterF4.h>
	#endif

	#ifdef VHAL_STM32_F4_ADC
		#include <Adapter/Port/STM32/F4/AdcAdapterF4.h>
	#endif

	#ifdef VHAL_STM32_F4_DAC
		#include <Adapter/Port/STM32/F4/DacAdapterF4.h>
	#endif

	#ifdef VHAL_STM32_F4_IWDG
		#include <Adapter/Port/STM32/F4/IwdgAdapterF4.h>
	#endif

	#ifdef VHAL_STM32_F4_FLASH
		#include <Adapter/Port/STM32/F4/FlashAdapterF4.h>
	#endif

	#ifdef VHAL_STM32_F4_RNG
		#include <Adapter/Port/STM32/F4/RngAdapterF4.h>
	#endif

	#ifdef VHAL_STM32_F4_RTC
		#include <Adapter/Port/STM32/F4/RtcAdapterF4.h>
	#endif

	#ifdef VHAL_STM32_F4_POWER
		#include <Adapter/Port/STM32/F4/PowerAdapterF4.h>
	#endif

	#ifdef VHAL_STM32_F4_DMA
		#include <Adapter/Port/STM32/F4/DmaAdapterF4.h>
	#endif

	#ifdef VHAL_STM32_F4_I2S
		#include <Adapter/Port/STM32/F4/I2sAdapterF4.h>
	#endif

	#if defined(VHAL_STM32_F4_CAN) && defined(CAN1)
		#include <Adapter/Port/STM32/F4/CanAdapterF4.h>
	#endif

	#if defined(VHAL_STM32_F4_USB) && defined(USB_OTG_FS)
		#include <Adapter/Port/STM32/F4/UsbDeviceAdapterF4.h>
	#endif


// ==================== STM32G0 ====================
#elif defined(VHAL_STM32_G0)

	#include <Adapter/Port/STM32/G0/GpioAdapterG0.h>

	#ifdef VHAL_STM32_G0_UART
		#include <Adapter/Port/STM32/G0/UartAdapterG0.h>
	#endif

	#ifdef VHAL_STM32_G0_DMA
		#include <Adapter/Port/STM32/G0/DmaAdapterG0.h>
	#endif

	#ifdef VHAL_STM32_G0_I2C
		#include <Adapter/Port/STM32/G0/I2cAdapterG0.h>
	#endif

	#ifdef VHAL_STM32_G0_TIM
		#include <Adapter/Port/STM32/G0/TimAdapterG0.h>
	#endif

	#ifdef VHAL_STM32_G0_ADC
		#include <Adapter/Port/STM32/G0/AdcAdapterG0.h>
	#endif

	#ifdef VHAL_STM32_G0_DAC
		#include <Adapter/Port/STM32/G0/DacAdapterG0.h>
	#endif

	#ifdef VHAL_STM32_G0_IWDG
		#include <Adapter/Port/STM32/G0/IwdgAdapterG0.h>
	#endif

	#ifdef VHAL_STM32_G0_RNG
		#include <Adapter/Port/STM32/G0/RngAdapterG0.h>
	#endif

	#ifdef VHAL_STM32_G0_RTC
		#include <Adapter/Port/STM32/G0/RtcAdapterG0.h>
	#endif

	#ifdef VHAL_STM32_G0_POWER
		#include <Adapter/Port/STM32/G0/PowerAdapterG0.h>
	#endif

	#ifdef VHAL_STM32_G0_FLASH
		#include <Adapter/Port/STM32/G0/FlashAdapterG0.h>
	#endif

	#ifdef VHAL_STM32_G0_SPI
		#include <Adapter/Port/STM32/G0/SpiAdapterG0.h>
	#endif

	#ifdef VHAL_STM32_G0_I2S
		#include <Adapter/Port/STM32/G0/I2sAdapterG0.h>
	#endif

	#ifdef VHAL_STM32_G0_COMP
		#include <Adapter/Port/STM32/G0/CompAdapterG0.h>
	#endif

	#if defined(VHAL_STM32_G0_CAN) && defined(FDCAN1)
		#include <Adapter/Port/STM32/G0/CanAdapterG0.h>
	#endif


// ==================== STM32G4 ====================
#elif defined(VHAL_STM32_G4)

	#include <Adapter/Port/STM32/G4/GpioAdapterG4.h>

	#ifdef VHAL_STM32_G4_UART
		#include <Adapter/Port/STM32/G4/UartAdapterG4.h>
	#endif

	#ifdef VHAL_STM32_G4_DMA
		#include <Adapter/Port/STM32/G4/DmaAdapterG4.h>
	#endif

	#ifdef VHAL_STM32_G4_I2C
		#include <Adapter/Port/STM32/G4/I2cAdapterG4.h>
	#endif

	#ifdef VHAL_STM32_G4_TIM
		#include <Adapter/Port/STM32/G4/TimAdapterG4.h>
	#endif

	#ifdef VHAL_STM32_G4_ADC
		#include <Adapter/Port/STM32/G4/AdcAdapterG4.h>
	#endif

	#ifdef VHAL_STM32_G4_DAC
		#include <Adapter/Port/STM32/G4/DacAdapterG4.h>
		#include <Adapter/Port/STM32/G4/DacPairAdapterG4.h>
	#endif

	#ifdef VHAL_STM32_G4_COMP
		#include <Adapter/Port/STM32/G4/CompAdapterG4.h>
	#endif

	#ifdef VHAL_STM32_G4_IWDG
		#include <Adapter/Port/STM32/G4/IwdgAdapterG4.h>
	#endif

	#ifdef VHAL_STM32_G4_RNG
		#include <Adapter/Port/STM32/G4/RngAdapterG4.h>
	#endif

	#ifdef VHAL_STM32_G4_RTC
		#include <Adapter/Port/STM32/G4/RtcAdapterG4.h>
	#endif

	#ifdef VHAL_STM32_G4_POWER
		#include <Adapter/Port/STM32/G4/PowerAdapterG4.h>
	#endif

	#ifdef VHAL_STM32_G4_FLASH
		#include <Adapter/Port/STM32/G4/FlashAdapterG4.h>
	#endif

	#ifdef VHAL_STM32_G4_OPAMP
		#include <Adapter/Port/STM32/G4/OpampAdapterG4.h>
	#endif

	#ifdef VHAL_STM32_G4_SPI
		#include <Adapter/Port/STM32/G4/SpiAdapterG4.h>
	#endif

	#ifdef VHAL_STM32_G4_I2S
		#include <Adapter/Port/STM32/G4/I2sAdapterG4.h>
	#endif

	#ifdef VHAL_STM32_G4_USB
		#include <Adapter/Port/STM32/G4/UsbDeviceAdapterG4.h>
	#endif

	#if defined(VHAL_STM32_G4_CAN) && defined(FDCAN1)
		#include <Adapter/Port/STM32/G4/CanAdapterG4.h>
	#endif

#endif
