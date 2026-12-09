#pragma once
#include <Drivers/Memory/BlockDevice/BlockDeviceMemory.h>
#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Utilities/Result/ResultStatus.h>


namespace DemoVubSd {
	// Sets the microSD card up: slot 0, 4-bit, 20 MHz, on the slot's IOMUX pins, with the card's supply from on-chip LDO channel 4 at 3300 mV.
	// The card's capacity is read into the block view. Until this returns ok, GetStorage() has no capacity and the transfers are refused.
	ResultStatus InitializeStorage();

	// The result of InitializeStorage(), as the demo prints it.
	ResultStatus StorageInitializationStatus();

	// The card's sector count, as read at InitializeStorage(). 0 while the card is not ready.
	uint32 StorageBlockCount();

	// The byte view of the card, for the transfers. Its capacity is 0 until InitializeStorage() has returned ok.
	BlockDeviceMemory<512>& GetStorage();

	// The card as the block device of a file system, with 512-byte blocks: the device GetStorage() views. A file system mounts it, and a
	// raw write to the card must come after the file system has been unmounted.
	IBlockDevice& GetBlockDevice();
}
