// expect: bInterval of a full-speed isochronous endpoint is 1
#include <Protocols/Usb/Descriptor/UsbConfigurationDescriptor.h>

constexpr std::array<uint8, 7> endpointBytes = MakeUsbEndpointDescriptor(0x81, UsbEndpointType::Isochronous, 192, 4);
