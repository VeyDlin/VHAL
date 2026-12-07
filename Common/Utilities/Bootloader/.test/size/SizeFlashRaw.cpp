#include "SizeDevice.h"
#include "SizeLink.h"
#include <Utilities/Bootloader/PacketProtocol.h>


// FLASHBootloader and the packet protocol over a raw link with 64-byte MTU: the USB shape. The objects are static, as in SizeFlashCsp.
// The raw baseline subtracts the same link, so the link cancels.
SizeRawLink sizeLink;
AFLASH sizeFlash;
SizeDevice<FLASHBootloader<>> sizeDevice(sizeFlash, SizeMemoryStart, SizeMemorySize);
PacketProtocol<SizeDevice<FLASHBootloader<>>> sizeProtocol(sizeLink, sizeDevice);


void SizeRun() {
	(void)sizeProtocol.Initialize();
	SizeRound(sizeProtocol);
}
