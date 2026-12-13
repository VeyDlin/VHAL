// expect: sync type and usage are isochronous only
#include <Protocols/Usb/Descriptor/UsbConfigurationDescriptor.h>

constexpr std::array<uint8, 7> endpointBytes = MakeUsbEndpointDescriptor(0x81, UsbEndpointType::Bulk, 64, 0, UsbIsoSync::Asynchronous);
