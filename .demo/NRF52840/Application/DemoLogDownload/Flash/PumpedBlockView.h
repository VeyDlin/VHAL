#pragma once
#include <Drivers/Memory/Nor/SpiNor.h>
#include <Drivers/Memory/Nor/SpiNorBlockView.h>
#include <System/System.h>
#include <Utilities/Result/ResultStatus.h>


namespace DemoLogDownload {
	// The 64 KB block view of the flash, which the log formats and writes through. A wait for the part to end an operation calls the pump
	// between two polls, so the USB device keeps answering during the 45 s format: the pump runs the device's Process() and reports whether
	// the wait may go on. The format is the only long wait, and it runs in the main loop, so the pump never runs in an interrupt.
	class PumpedBlockView : public SpiNorBlockView<SpiNor<Address3>, 65536U> {
	public:
		// The pump of the waits. It returns false when the operation must stop: the wait then fails with notReady.
		using PumpFunction = bool (*)();


	private:
		static inline PumpFunction pump = nullptr;
		// The interval between two polls of a busy part, in milliseconds.
		static constexpr uint32 pollIntervalMs = 1U;


	public:
		explicit PumpedBlockView(SpiNor<Address3>& flash) : SpiNorBlockView<SpiNor<Address3>, 65536U>(flash) {
		}


		// Sets the pump. Called once, before the log is used. Null means no pump: the waits then poll the part alone.
		static void SetPump(PumpFunction value) {
			pump = value;
		}


		// Waits for the part to end its operation, for timeoutMs at most (0 means one poll). The poll is the part's own, with a zero
		// timeout, so the pump runs between two polls and never inside the part's driver.
		ResultStatus WaitReady(uint32 timeoutMs) override {
			uint64 startMs = System::GetMs();
			while (true) {
				ResultStatus status = SpiNorBlockView<SpiNor<Address3>, 65536U>::WaitReady(0U);
				if (status != ResultStatus::timeout) {
					return status;
				}

				if (pump != nullptr && !pump()) {
					return ResultStatus::notReady;
				}

				if (timeoutMs == 0U || System::GetMs() - startMs >= timeoutMs) {
					return ResultStatus::timeout;
				}

				System::DelayMs(pollIntervalMs);
			}
		}
	};
}
