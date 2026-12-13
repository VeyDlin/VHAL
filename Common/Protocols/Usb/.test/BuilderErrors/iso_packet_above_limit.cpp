// expect: full-speed isochronous packets are 1 to 1023 bytes
#include <Protocols/Usb/Descriptor/UsbConfigurationDescriptor.h>

constexpr std::array<uint8, 7> endpointBytes = MakeUsbEndpointDescriptor(0x81, UsbEndpointType::Isochronous, 1024, 1);
