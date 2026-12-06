#pragma once
// Desktop stand-in for the sdkconfig.h that the ESP-IDF build generates. Only the option the socket adapter reads is set: the
// certificate bundle is built in, so the adapter attaches it when no CA certificate is given.
#define CONFIG_MBEDTLS_CERTIFICATE_BUNDLE 1
