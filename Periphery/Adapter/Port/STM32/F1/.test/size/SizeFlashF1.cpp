// Size probe of the F1 FLASH adapter: one translation unit for the Cortex-M3 of the F103 medium-density part (the Blue Pill), with the CMSIS
// headers of the part. The device header comes first, so the FLASH block and its macros are known when Platform.h and the adapter are read.
// The probe calls the members of the adapter, so the code of the port is in the object. The size tool prints its text and its data and bss,
// which is the RAM the adapter takes.
#include <stm32f1xx.h>
#include <VHALConfig.h>
#include <Adapter/Port/STM32/Platform.h>
#include <Adapter/Port/STM32/F1/FLASHAdapterF1.h>


namespace {


FLASHAdapterF1 flash(FLASH);


}


ResultStatus SizeFlashF1Probe() {
	FLASHAdapterF1::Parameters parameters;
	parameters.startAddress = FLASH_BASE;
	parameters.endAddress = FLASH_BASE + 128 * 1024;
	ResultStatus status = flash.SetParameters(parameters);

	status = flash.Unlock();
	status = flash.StartSectorErase(3);
	status = flash.WaitOperation(40);
	status = flash.SectorErase(4);
	status = flash.PageErase(reinterpret_cast<uint8 *>(static_cast<uintptr_t>(FLASH_BASE + 5 * 1024)));
	status = flash.MassErase();
	status = flash.GetStatus();
	status = flash.ClearStatusFlags();
	status = flash.Lock();

	uint8 bytes[4] = { 0, 1, 2, 3 };
	status = flash.Read(reinterpret_cast<const uint8 *>(static_cast<uintptr_t>(FLASH_BASE)), std::span<uint8>(bytes));
	status = flash.Write(reinterpret_cast<uint16 *>(static_cast<uintptr_t>(FLASH_BASE)), 0x1234);
	uint32 words[1] = { 0x12345678U };
	status = flash.WriteData(reinterpret_cast<uint32 *>(static_cast<uintptr_t>(FLASH_BASE)), words, sizeof(words));

	uint32 sector = flash.GetSectorNumber(FLASH_BASE + 1024);
	sector += flash.GetSectorStart(sector) + flash.GetSectorSize(sector) + flash.GetEraseTimeoutMs(sector);
	status = flash.SetReadProtectionLevel(FLASHAdapterF1::FlashProtectionLevel::Level1);
	status = flash.DisableReadProtection();
	status = flash.UnlockOptionBytes();
	status = flash.LockOptionBytes();
	Result<uint32> optionBytes = flash.ReadOptionBytes();
	status = flash.WriteOptionBytes(*optionBytes);

	if (flash.IsOperationBusy() || flash.IsReadProtected() || flash.IsOptionBytesLocked()) {
		status = ResultStatus::busy;
	}

	return status;
}
