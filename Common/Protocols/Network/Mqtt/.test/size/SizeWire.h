#pragma once
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>


// Every size program runs SizeRun() once from main. Each configuration file and each baseline file defines it.
void SizeRun();


// The tick of the clock. Each read advances it, so the times and the bytes that the fakes give change at run time, and no call is folded away.
inline volatile uint32 sizeTicks = 0U;


// The sum of the values that the programs hand to SizeSink. It is volatile, so the calls that compute a value stay in every program.
inline volatile uint32 sizeSink = 0U;


inline uint32 SizeClock() {
	sizeTicks = sizeTicks + 1U;
	return sizeTicks;
}


inline void SizeSink(uint32 value) {
	sizeSink = sizeSink + value;
}


// The byte stream of the client's fake transport. Write keeps the count of the bytes and takes them all. Read returns no bytes or a full
// buffer, chosen by the clock, and fills the buffer with clock bytes, so both answers and the decoding of the bytes stay in every program.
class SizeTransport {
public:
	ResultStatus Open(const char* host, uint16 port) {
		SizeSink(static_cast<uint32>(port));
		static_cast<void>(host);
		open = true;
		return ResultStatus::ok;
	}


	ResultStatus Close() {
		open = false;
		return ResultStatus::ok;
	}


	bool IsOpen() const {
		return open;
	}


	ResultStatus Write(std::span<const uint8> bytes, uint32 timeoutMs) {
		SizeSink(static_cast<uint32>(bytes.size()) + timeoutMs);
		return ResultStatus::ok;
	}


	Result<uint32> Read(std::span<uint8> buffer, uint32 timeoutMs) {
		uint32 tick = SizeClock();
		SizeSink(timeoutMs);
		if ((tick & 1U) == 0U) {
			return static_cast<uint32>(0U);
		}

		for (uint8& byte : buffer) {
			byte = static_cast<uint8>(tick);
		}

		return static_cast<uint32>(buffer.size());
	}


private:
	volatile bool open = false;
};


// The connection of the broker's fake listener. It has the same members as SizeTransport, and it shares no state with it.
class SizeConnection {
public:
	ResultStatus Write(std::span<const uint8> bytes, uint32 timeoutMs) {
		SizeSink(static_cast<uint32>(bytes.size()) + timeoutMs);
		return ResultStatus::ok;
	}


	Result<uint32> Read(std::span<uint8> buffer, uint32 timeoutMs) {
		uint32 tick = SizeClock();
		SizeSink(timeoutMs);
		if ((tick & 1U) == 0U) {
			return static_cast<uint32>(0U);
		}

		for (uint8& byte : buffer) {
			byte = static_cast<uint8>(tick);
		}

		return static_cast<uint32>(buffer.size());
	}


	ResultStatus Close() {
		open = false;
		return ResultStatus::ok;
	}


	bool IsOpen() const {
		return open;
	}


private:
	volatile bool open = true;
};


// The listener of the broker's fake. Accept hands out a connection, or times out by the clock, and Close stops it.
class SizeListener {
public:
	using ConnectionType = SizeConnection;


	Result<SizeConnection> Accept(uint32 timeoutMs) {
		SizeSink(timeoutMs);
		if ((SizeClock() & 3U) == 0U) {
			return ResultStatus::timeout;
		}

		return SizeConnection();
	}


	ResultStatus Close() {
		SizeSink(1U);
		return ResultStatus::ok;
	}
};
