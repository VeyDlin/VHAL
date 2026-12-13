#pragma once


namespace DemoLogDownload {
	// The log download device: a record log of SensorRecord over the flash, and a vendor bulk device that fills the log and streams the raw
	// region to the PC. Run starts the device and never returns; the board is reset to stop it.
	void Run();
}
