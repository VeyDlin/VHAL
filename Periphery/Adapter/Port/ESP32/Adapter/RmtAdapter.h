#pragma once
#include <Adapter/IAdapter.h>
#include <Utilities/Callback/Function.h>

#define VHAL_RMT_ADAPTER


// Sends a byte buffer as timed pulses. Each bit becomes one high and one low part, whose durations are given per bit value, and the
// bytes go out most significant bit first. After the bits the line is held low for the reset time, when one is set.
// The durations are rounded to the nearest tick of the resolution.
class RmtAdapter : public IAdapter {
public:
	struct BitShape {
		uint32 highNanoseconds = 0U;
		uint32 lowNanoseconds = 0U;
	};

	struct BitTiming {
		BitShape zero;
		BitShape one;
		uint32 resetMicroseconds = 0U;
	};

	struct Parameters {
		int pin = -1;
		uint32 resolutionHz = 20000000U;
		// The number of RMT symbols of one memory block. Zero takes the smallest block of the chip.
		uint32 memorySymbols = 0U;
		// Requests DMA for the channel. A chip without DMA for the RMT refuses it with notSupported.
		bool useDma = false;
		BitTiming timing = {};
	};


public:
	// Runs in the interrupt when the last transmission of a frame ends. When the reset cannot be queued after the bytes have already ended,
	// it runs inside Transmit() instead. The caller must not block in it. See "Changing a callback while its interrupt may run" in the wiki.
	Callback::Function<void()> onComplete;


public:
	RmtAdapter() = default;


	// Replaces onComplete while its interrupt may run. See "Changing a callback while its interrupt may run" in the wiki.
	void SetOnComplete(Callback::Function<void()> handler) {
		System::CriticalSection(true);
		onComplete = handler;
		System::CriticalSection(false);
	}


	// Sets the channel and the timing. Busy while a frame runs, and the old channel is freed first.
	virtual ResultStatus SetParameters(Parameters val) = 0;

	// Starts a frame of size bytes. The caller keeps the bytes until the frame ends, that is until IsBusy() is false.
	virtual ResultStatus Transmit(const uint8* bytes, uint32 size) = 0;

	// True from the start of a frame until its last transmission ends.
	virtual bool IsBusy() const = 0;

	// Waits up to timeoutMs for the frame to end: ok when it has ended, timeout when it has not, noInit without parameters.
	virtual ResultStatus Wait(uint32 timeoutMs) = 0;


protected:
	Parameters parameters;
};
