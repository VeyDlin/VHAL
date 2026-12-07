#include "SizeDevice.h"
#include "SizeLink.h"


// FLASHBootloader over CompactStreamingProtocol<20, 4> on the packet link: the BLE shape. The objects are static, as a device of a
// firmware is, so the RAM of the row holds the bootloader's buffers. The packet link is the baseline's, and it cancels.
SizePacketLink sizePacketLink;
SizeCspLink sizeLink(sizePacketLink);
AFLASH sizeFlash;
SizeDevice<FLASHBootloader<>> sizeDevice(sizeLink, sizeFlash, SizeMemoryStart, SizeMemorySize);


void SizeRun() {
	(void)sizeDevice.Initialize();
	SizeRound(sizeDevice);
}
