#pragma once
// Desktop stand-in for the interrupt sources of the ESP32-P4 (components/soc/esp32p4/include/soc/interrupts.h, ESP-IDF 5.5.2). Only
// the source the USB OTG HS core uses is defined. Its value is the enum position of ETS_USB_OTG_INTR_SOURCE in that header, which
// matches TRM Table 11.4-1 (source 93, USB 2.0 High-Speed OTG).


#define ETS_USB_OTG_INTR_SOURCE 93
