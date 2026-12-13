#pragma once


namespace DemoRingStoreDownload {
	// The ring store download device: a ring store of SensorRecord over the flash, and a vendor bulk device that fills the store and streams the raw
	// region to the PC. Run starts the device and never returns; the board is reset to stop it.
	void Run();
}
