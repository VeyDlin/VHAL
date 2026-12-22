#pragma once
// Desktop stand-in for the ESP-IDF SoC capability macros that LedcAdapterESP.h reads. The values describe the ESP32-S3 LEDC.
#define SOC_LEDC_SUPPORT_HS_MODE 1
#define SOC_LEDC_CHANNEL_NUM 8
#define SOC_LEDC_TIMER_BIT_WIDTH 20
#define SOC_LEDC_SUPPORT_FADE_STOP 1

// The I2S stand-in models the standard (STD) mode only. TDM, PDM and APLL are switched off, so their code paths are not compiled
// on the host.
#define SOC_I2S_SUPPORTS_APLL 0
#define SOC_I2S_SUPPORTS_TDM 0
#define SOC_I2S_SUPPORTS_PDM_RX 0
#define SOC_I2S_SUPPORTS_PDM_TX 0
#define SOC_I2S_HW_VERSION_1 0

// The ADC bit width limits of the RTC-controlled oneshot path, as in the ESP32-S3 soc_caps.h of ESP-IDF v5.5.2.
#define SOC_ADC_RTC_MIN_BITWIDTH 12
#define SOC_ADC_RTC_MAX_BITWIDTH 12

// The RMT stand-in models the classic ESP32 (soc/esp32/include/soc/soc_caps.h, ESP-IDF v5.5.2): the RMT is supported (line 85), it has
// eight TX candidates per group (line 280) and 64 words per channel (line 283). The classic chip has no DMA for the RMT, so
// SOC_RMT_SUPPORT_DMA is not defined here, as it is not defined in that header.
#define SOC_RMT_SUPPORTED 1
#define SOC_RMT_TX_CANDIDATES_PER_GROUP 8
#define SOC_RMT_MEM_WORDS_PER_CHANNEL 64

// The DAC stand-in models the classic ESP32, which has a two-channel DAC (soc/esp32/include/soc/soc_caps.h, ESP-IDF v5.5.2).
// The ESP32-S3 has no DAC, so these values are the only ones that differ from that chip.
#define SOC_DAC_SUPPORTED 1
#define SOC_DAC_CHAN_NUM 2

// The I2C limits of the ESP32-C6 (soc/esp32c6/include/soc/soc_caps.h, ESP-IDF v5.5.2): a 32-byte hardware FIFO (line 245), and a
// stretch cause the driver can read (line 256). A test for a chip without the cause defines the option to 0 before this header.
#ifndef SOC_I2C_FIFO_LEN
#define SOC_I2C_FIFO_LEN 32
#endif
#ifndef SOC_I2C_SLAVE_CAN_GET_STRETCH_CAUSE
#define SOC_I2C_SLAVE_CAN_GET_STRETCH_CAUSE 1
#endif
