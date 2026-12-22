#pragma once
#include <VHAL.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


// A LED code on an SPI bus: each LED bit is bitsPerBit SPI bits, and the patterns give the SPI bits of a 0 and of a 1, most significant bit
// first. The bus clock is kept between minimumClockHz and maximumClockHz, which is the window of the code, and the reset is
// resetMicroseconds of low level at maximumClockHz.
struct SpiLedCode {
	uint8 bitsPerBit;
	uint8 zeroPattern;
	uint8 onePattern;
	uint32 minimumClockHz;
	uint32 maximumClockHz;
	uint32 resetMicroseconds;
};


// The 3-bit code of the original WS2812B: a 0 is 100 and a 1 is 110, so one SPI bit is 350 to 475 ns on the window of 2105264 to
// 2857142 Hz. The windows and their sources are in the header of RmtLedTransport.h.
inline constexpr SpiLedCode Ws2812bSpiCode{ 3U, 0b100U, 0b110U, 2105264U, 2857142U, 300U };


// The 4-bit code of WS2812B-V5 and SK6812: a 0 is 1000 and a 1 is 1100, so one SPI bit is 312.5 to 333.3 ns on the window of 3000000 to
// 3200000 Hz.
inline constexpr SpiLedCode Ws2812bV5Sk6812SpiCode{ 4U, 0b1000U, 0b1100U, 3000000U, 3200000U, 300U };


// The size of the SPI buffer of a frame of FrameBytes bytes with the code: one lead byte, bitsPerBit bytes for each frame byte, and the
// reset bytes, which are the reset time at the maximum clock, rounded up to whole bytes.
template<uint32 FrameBytes, SpiLedCode Code>
inline constexpr uint64 SpiLedBufferBytes = 1U + static_cast<uint64>(FrameBytes) * Code.bitsPerBit + (static_cast<uint64>(Code.resetMicroseconds) * Code.maximumClockHz + 7999999U) / 8000000U;


// Sends a LED frame through an SPI adapter, one MOSI bit per SPI bit. The buffer is the lead zero byte, the coded frame packed most
// significant bit first, and zero bytes for the reset at maximumClockHz. It is kept in the transport, and each byte of the frame takes
// bitsPerBit bytes of it: a GRB pixel takes 9 bytes with the 3-bit code and 12 with the 4-bit code, and an RGBW pixel 12 and 16. Each
// port needs its own memory for DMA: on a port that reads only internal RAM, the transport object must be in internal RAM too, and
// CheckDmaBuffer decides for each Send.
//
// Init() sets the clock to the maximum of the window and refuses the transport with notSupported when the clock read back is outside
// the window. Send() starts the frame with BeginWriteBytes. When the port returns notSupported, Send() calls the synchronous WriteArray
// instead, and the frame has ended when Send() returns. A synchronous write blocks for the whole frame: its time is the coded bytes times
// 8 divided by the clock, so 60 GRB pixels of the 3-bit code at 2.5 MHz take 540 x 8 / 2.5 MHz = 1.73 ms. The STM32 F1, F4, G0 and G4
// ports write the frame in a loop on the CPU that waits for each TXE flag (Periphery/Adapter/Port/STM32/F4/SpiAdapterF4.h:418-440), so an
// interrupt that lasts longer than the port can buffer leaves a gap in the frame. With the 4-bit code a byte ends at the end of a code, so
// a gap only lengthens a low part. With the 3-bit code a byte can end inside a high part, so a gap can turn a 0 into a 1. The base class
// returns notSupported for BeginWriteBytes (Periphery/Adapter/SpiAdapter.h:361-367). Of the ports, only the ESP32 overrides it
// (Periphery/Adapter/Port/ESP32/Common/SpiAdapterESP.h:99); the wiki page of this group lists the ports that take the fallback.
//
// Send() returns invalidParameter for a frame of another size, and noInit before a successful Init(). It returns busy while a frame
// runs in the background, and IsBusy() polls WaitWriteBytes(0): only a timeout is busy.
template<typename SpiType, uint32 FrameBytes, SpiLedCode Code>
class SpiLedTransport {
	static_assert(Code.bitsPerBit >= 3U && Code.bitsPerBit <= 8U, "SpiLedCode: bitsPerBit must be from 3 to 8.");
	static_assert(Code.zeroPattern < (1U << Code.bitsPerBit), "SpiLedCode: zeroPattern must fit in bitsPerBit bits.");
	static_assert(Code.onePattern < (1U << Code.bitsPerBit), "SpiLedCode: onePattern must fit in bitsPerBit bits.");
	static_assert((Code.zeroPattern & 1U) == 0U, "SpiLedCode: zeroPattern must end in 0.");
	static_assert((Code.onePattern & 1U) == 0U, "SpiLedCode: onePattern must end in 0.");
	static_assert((Code.zeroPattern >> (Code.bitsPerBit - 1U)) == 1U, "SpiLedCode: zeroPattern must start with 1.");
	static_assert((Code.onePattern >> (Code.bitsPerBit - 1U)) == 1U, "SpiLedCode: onePattern must start with 1.");
	static_assert(Code.minimumClockHz <= Code.maximumClockHz, "SpiLedCode: minimumClockHz must not exceed maximumClockHz.");


public:
	static constexpr uint32 BufferBytes = static_cast<uint32>(SpiLedBufferBytes<FrameBytes, Code>);
	static_assert(SpiLedBufferBytes<FrameBytes, Code> <= 65535U, "SpiLedTransport: the SPI buffer must be at most 65535 bytes.");


private:
	SpiType& spiAdapter;
	std::array<uint8, BufferBytes> buffer{};
	bool initialized = false;


public:
	explicit SpiLedTransport(SpiType& spiAdapterValue) : spiAdapter(spiAdapterValue) { }


	// Sets the bus clock to the maximum of the code and checks the clock the port reads back. Returns notSupported when that clock is
	// outside the window of the code, and the transport stays refused; returns the port's status when SetClock fails.
	ResultStatus Init() {
		initialized = false;
		Result<uint32> clockStatus = spiAdapter.SetClock(Code.maximumClockHz);
		if (!clockStatus.IsOk()) {
			return clockStatus.Error();
		}

		const uint32 clockHz = spiAdapter.ClockHz();
		if (clockHz < Code.minimumClockHz || clockHz > Code.maximumClockHz) {
			return ResultStatus::notSupported;
		}

		initialized = true;
		return ResultStatus::ok;
	}


	// Starts a frame of FrameBytes bytes. Returns busy while a background frame runs, invalidParameter for another size, and noInit
	// before a successful Init(). Otherwise returns the status of the port's write.
	ResultStatus Send(std::span<const uint8> bytes) {
		if (!initialized) {
			return ResultStatus::noInit;
		}

		if (bytes.size() != FrameBytes) {
			return ResultStatus::invalidParameter;
		}

		if (IsBusy()) {
			return ResultStatus::busy;
		}

		Encode(bytes);
		const ResultStatus dmaStatus = spiAdapter.CheckDmaBuffer(buffer.data(), BufferBytes);
		if (dmaStatus != ResultStatus::ok) {
			return dmaStatus;
		}

		const ResultStatus beginStatus = spiAdapter.BeginWriteBytes(buffer.data(), BufferBytes);
		if (beginStatus != ResultStatus::notSupported) {
			return beginStatus;
		}

		return spiAdapter.WriteArray(buffer.data(), BufferBytes);
	}


	// True while a background frame runs: the port's WaitWriteBytes(0) times out.
	bool IsBusy() {
		return spiAdapter.WaitWriteBytes(0U) == ResultStatus::timeout;
	}


private:
	// Codes the frame into the buffer: the lead byte and the reset are zero, and each LED bit is its pattern, most significant bit first.
	void Encode(std::span<const uint8> bytes) {
		buffer.fill(0U);
		uint32 spiBit = 0U;
		for (uint32 byteIndex = 0U; byteIndex < FrameBytes; byteIndex++) {
			for (uint32 bitIndex = 0U; bitIndex < 8U; bitIndex++) {
				const uint32 shift = 7U - bitIndex;
				const uint32 pattern = ((bytes[byteIndex] >> shift) & 1U) != 0U ? Code.onePattern : Code.zeroPattern;
				for (uint32 patternBit = 0U; patternBit < Code.bitsPerBit; patternBit++) {
					const uint32 patternShift = Code.bitsPerBit - 1U - patternBit;
					if (((pattern >> patternShift) & 1U) != 0U) {
						const uint32 position = spiBit + patternBit;
						buffer[1U + position / 8U] |= static_cast<uint8>(0x80U >> (position % 8U));
					}
				}

				spiBit += Code.bitsPerBit;
			}
		}
	}
};
