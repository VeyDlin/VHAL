#pragma once
// Stand-in for the VHAL umbrella header, for the EEPROM size programs only. The real one selects a port, which a probe compile does
// not have. The System declaration is kept, and the clock and the delay a program reaches are defined here as stubs: a probe measures
// code, and no program runs its wait loops. The I2C adapter is an interface with the three calls the driver makes, so the probe pays
// the virtual call of a port adapter and no bus code.
#include <System/System.h>
#include <Utilities/Result/ResultStatus.h>


inline uint64 System::GetMs() {
	return 0;
}


inline void System::DelayMs(uint32 delay) {
	(void)delay;
}


class AI2C {
public:
	virtual ~AI2C() = default;


	virtual ResultStatus CheckDevice(uint8 deviceAddress, uint16 repeat = 1) = 0;
	virtual ResultStatus WriteByteArray(uint8 device, uint16 address, uint8 addressSize, uint8* writeData, uint32 dataSize) = 0;
	virtual ResultStatus ReadByteArray(uint8 device, uint16 address, uint8 addressSize, uint8* readData, uint32 dataSize) = 0;
};
