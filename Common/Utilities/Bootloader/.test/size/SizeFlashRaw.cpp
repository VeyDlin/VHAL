#include "SizeDevice.h"
#include "SizeLink.h"


// FLASHBootloader over a raw link with no protocol, 64-byte MTU: the USB shape. The objects are static, as in SizeFlashCsp. The raw
// baseline subtracts the same link, so the link cancels.
SizeRawLink sizeLink;
AFLASH sizeFlash;
SizeDevice<FLASHBootloader<>> sizeDevice(sizeLink, sizeFlash, SizeMemoryStart, SizeMemorySize);


void SizeRun() {
	(void)sizeDevice.Initialize();
	SizeRound(sizeDevice);
}
