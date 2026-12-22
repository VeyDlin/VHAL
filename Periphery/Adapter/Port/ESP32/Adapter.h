#pragma once
#include "Platform.h"

#include <Adapter/Port/ESP32/Common/GpioAdapterESP.h>

#ifdef VHAL_ESP32_UART
	#include <Adapter/Port/ESP32/Common/UartAdapterESP.h>
#endif

#ifdef VHAL_ESP32_SPI
	#include <Adapter/Port/ESP32/Common/SpiAdapterESP.h>
#endif

#ifdef VHAL_ESP32_I2C
	#include <Adapter/Port/ESP32/Common/I2cAdapterESP.h>
#endif

#ifdef VHAL_ESP32_ADC
	#include <Adapter/Port/ESP32/Common/AdcAdapterESP.h>
#endif

#ifdef VHAL_ESP32_DAC
	#if !SOC_DAC_SUPPORTED
		#error "VHAL: DAC is not supported on this ESP32 chip"
	#endif
	#include <Adapter/Port/ESP32/Common/DacAdapterESP.h>
#endif

#ifdef VHAL_ESP32_I2S
	#include <Adapter/Port/ESP32/Common/I2sAdapterESP.h>
#endif

#ifdef VHAL_ESP32_GPTIMER
	#include <Adapter/Port/ESP32/Common/GPTimerAdapterESP.h>
#endif

#ifdef VHAL_ESP32_IWDG
	#include <Adapter/Port/ESP32/Common/IwdgAdapterESP.h>
#endif

#ifdef VHAL_ESP32_LEDC
	#include <Adapter/Port/ESP32/Common/LedcAdapterESP.h>
#endif

#ifdef VHAL_ESP32_MCPWM
	#include <Adapter/Port/ESP32/Common/McpwmAdapterESP.h>
#endif

#ifdef VHAL_ESP32_RMT
	#include <Adapter/Port/ESP32/Common/RmtAdapterESP.h>
#endif

#ifdef VHAL_ESP32_DSI
	#include <Adapter/Port/ESP32/Common/DsiAdapterESP.h>
#endif

#ifdef VHAL_ESP32_PPA
	#include <Adapter/Port/ESP32/Common/PpaAdapterESP.h>
#endif

#ifdef VHAL_ESP32_LDO
	#include <Adapter/Port/ESP32/Common/LdoAdapterESP.h>
#endif

#ifdef VHAL_ESP32_SDMMC
	#include <Adapter/Port/ESP32/Common/SdmmcAdapterESP.h>
#endif

#ifdef VHAL_ESP32_USB_DEVICE
	#include <Adapter/Port/ESP32/Common/UsbDeviceAdapterESP.h>
#endif

#ifdef VHAL_ESP32_WIFI
	#include <Adapter/Port/ESP32/Common/WiFiAdapterESP.h>
#endif

#ifdef VHAL_ESP32_BLE
	#include <Adapter/Port/ESP32/Common/BleAdapterESP.h>
#endif

#ifdef VHAL_ESP32_SOCKET
	#include <Adapter/Port/ESP32/Common/SocketAdapterESP.h>
	#include <Adapter/Port/ESP32/Common/SocketListenerAdapterESP.h>
	#include <Adapter/Port/ESP32/Common/DatagramAdapterESP.h>
#endif

#ifdef VHAL_ESP32_PARTITION
	#include <Adapter/Port/ESP32/Common/PartitionFlashESP.h>
#endif
