#pragma once
// Desktop stand-in for the sdkconfig.h that the ESP-IDF build generates. Only the option the socket adapter reads is set: the
// certificate bundle is built in, so the adapter attaches it when no CA certificate is given.
#define CONFIG_MBEDTLS_CERTIFICATE_BUNDLE 1
// The USB device adapter is the ESP32-P4 core only, and its header checks this option.
#define CONFIG_IDF_TARGET_ESP32P4 1

// The I2C slave adapter uses the version 2 slave driver (esp_driver_i2c/include/driver/i2c_slave.h, ESP-IDF v5.5.2). A test that
// needs the build without it defines the option to 0 before this header is first included.
#ifndef CONFIG_I2C_ENABLE_SLAVE_DRIVER_VERSION_2
#define CONFIG_I2C_ENABLE_SLAVE_DRIVER_VERSION_2 1
#endif

// The connections of the NimBLE host (Kconfig BT_NIMBLE_MAX_CONNECTIONS, its default).
#define CONFIG_BT_NIMBLE_MAX_CONNECTIONS 3
