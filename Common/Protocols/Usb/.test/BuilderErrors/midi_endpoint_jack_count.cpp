// expect: USB: a MIDI endpoint lists 1 to 16 embedded jacks
#include <Protocols/Usb/Class/Midi/UsbMidiBuilder.h>

constexpr std::array<uint8, usbMidiMaxCables> jackIds{};
constexpr auto jacks = MakeUsbMidiEndpointJacks(jackIds, 0);
