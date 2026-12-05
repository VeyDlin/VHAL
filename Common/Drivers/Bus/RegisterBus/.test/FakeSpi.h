#pragma once
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <vector>


// A fake SPI adapter with the public members SpiRegisterBus uses: Continuous, WriteArray and ReadArray. It logs chip-select
// windows and the bytes in each, in order. Reads return the bytes queued in reply, and 0xFF past its end.
//
// It also has the clock of a SPI port: SetClock sets it to the requested clock, or to minClockHz when the request is below what
// the port reaches, and returns the clock it set. Each chip-select window records the clock it ran at, and each SetClock call
// records its request, so a test can check the clock of every transaction.


enum class FakeSpiKind {
	Select,
	Release,
	Write,
	Read
};


struct FakeSpiEvent {
	FakeSpiKind kind;
	std::vector<uint8> bytes;
};


struct FakeSpiAdapter {
	std::vector<FakeSpiEvent> events;
	std::vector<uint8> reply;
	std::size_t replyIndex = 0;
	bool continuous = false;
	uint32 clockHz = 0;                    // The clock the port runs at. Zero is unknown.
	uint32 minClockHz = 0;                 // The lowest clock the port reaches. A lower request sets this clock instead.
	std::vector<uint32> setClockRequests;  // Every SetClock request, in order.
	std::vector<uint32> windowClocks;      // The clock of each chip-select window, in order.


	// Sets the clock to the request, or to minClockHz when the request is below it, and returns the clock it set.
	Result<uint32> SetClock(uint32 maxSpeedHz) {
		setClockRequests.push_back(maxSpeedHz);
		clockHz = maxSpeedHz < minClockHz ? minClockHz : maxSpeedHz;
		return Ok<uint32>(clockHz);
	}


	uint32 ClockHz() const {
		return clockHz;
	}


	void Continuous(bool enable) {
		if (enable) {
			events.push_back(FakeSpiEvent{ FakeSpiKind::Select, std::vector<uint8>() });
			windowClocks.push_back(clockHz);
		} else {
			events.push_back(FakeSpiEvent{ FakeSpiKind::Release, std::vector<uint8>() });
		}
		continuous = enable;
	}


	template<typename DataType>
	ResultStatus WriteArray(const DataType* buffer, uint32 size) {
		FakeSpiEvent event{ FakeSpiKind::Write, std::vector<uint8>() };
		for (uint32 index = 0; index < size; index++) {
			event.bytes.push_back(static_cast<uint8>(buffer[index]));
		}
		events.push_back(event);
		return ResultStatus::ok;
	}


	template<typename DataType>
	ResultStatus ReadArray(DataType* buffer, uint32 size) {
		FakeSpiEvent event{ FakeSpiKind::Read, std::vector<uint8>() };
		for (uint32 index = 0; index < size; index++) {
			uint8 value = replyIndex < reply.size() ? reply[replyIndex] : 0xFF;
			replyIndex++;
			buffer[index] = value;
			event.bytes.push_back(value);
		}
		events.push_back(event);
		return ResultStatus::ok;
	}
};
