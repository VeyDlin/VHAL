// expect: endpoint address bits 6..4 are reserved
#include <Protocols/Usb/Descriptor/UsbConfigurationDescriptor.h>

constexpr std::array<uint8, 9> interfaceBytes = MakeUsbInterfaceDescriptor(0, 0, 0xFF, 0, 0, 0);
constexpr std::array<uint8, 7> endpointBytes = { 7, 5, 0x11, 0x02, 64, 0, 0 };
constexpr std::array<uint8, 25> configuration = MakeUsbConfigurationDescriptor(1, 0, false, false, 50, interfaceBytes, endpointBytes);
