// expect: the 9-byte endpoint form is bulk
#include <Protocols/Usb/Descriptor/UsbConfigurationDescriptor.h>

constexpr std::array<uint8, 9> endpointBytes = MakeUsbAudioEndpointDescriptor(0x83, UsbEndpointType::Interrupt, 8, 1);
