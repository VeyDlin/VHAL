#include "SizeDevice.h"
#include "SizeLink.h"
#include <Utilities/Bootloader/Loader/AESFLASHBootloader.h>
#include <Utilities/Crypto/AES/AES.h>
#include <array>
// The probe is one source file, and the size programs link no other: the AES source is included here, as its own translation unit.
#include <Utilities/Crypto/AES/AES.cpp>


// AESFLASHBootloader<AES128> in CTR mode, the key size and mode the tests and the wiki use most, over CompactStreamingProtocol<20, 4>
// on the packet link. The key is an all-zero dummy: no key material is measured or kept. The objects are static, as in SizeFlashCsp.
SizePacketLink sizePacketLink;
SizeCspLink sizeLink(sizePacketLink);
AFLASH sizeFlash;
std::array<uint8, 16> sizeKey{};
AES<AESKeySize::AES128>::IV sizeIv{};
SizeDevice<AESFLASHBootloader<AESKeySize::AES128>> sizeDevice(
	sizeLink,
	sizeFlash,
	AESMode::CTR,
	sizeKey,
	SizeMemoryStart,
	SizeMemorySize,
	sizeIv
);


void SizeRun() {
	(void)sizeDevice.Initialize();
	SizeRound(sizeDevice);
}
