#include "SizeDevice.h"
#include "SizeLink.h"
#include <Utilities/Bootloader/PacketProtocol.h>


// FLASHBootloader and the packet protocol over CompactStreamingProtocol<20, 4> on the packet link: the BLE shape. The objects are
// static, as a device of a firmware is, so the RAM of the row holds the bootloader's buffers. The packet link is the baseline's, and
// it cancels.
SizePacketLink sizePacketLink;
SizeCspLink sizeLink(sizePacketLink);
AFLASH sizeFlash;
SizeDevice<FLASHBootloader<>> sizeDevice(sizeFlash, SizeMemoryStart, SizeMemorySize);
PacketProtocol<SizeDevice<FLASHBootloader<>>> sizeProtocol(sizeLink, sizeDevice);


void SizeRun() {
	(void)sizeProtocol.Initialize();
	SizeRound(sizeProtocol);
}
