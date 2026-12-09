#pragma once
// Desktop stand-in for ESP-IDF's components/hal/esp32p4/include/hal/sdmmc_ll.h (v5.5.2), line 89: slot 0 has no GPIO matrix, slot 1 has
// one. The ESP32-P4 value, which the model stands for. The classic ESP32 gives 0 for every slot (hal/esp32/include/hal/sdmmc_ll.h:86),
// and the ESP32-S3 gives 1 (hal/esp32s3/include/hal/sdmmc_ll.h:86).


#define SDMMC_LL_SLOT_SUPPORT_GPIO_MATRIX(SLOT_ID) ((SLOT_ID == 0) ? 0 : 1)
