#pragma once
#include <Drivers/Bus/FlashBus/IFlashBus.h>
#include <Utilities/Result/Result.h>
#include <array>
#include <atomic>
#include <concepts>
#include <cstddef>
#include <span>


// An adapter that can set its clock: ClockHz reports the clock it runs at (zero when unknown), and SetClock sets the fastest clock at
// or below a limit and returns the clock it set. Every SPIAdapter of the port has both.
template<typename Adapter>
concept SpiClockAdapter = requires(Adapter& spi, uint32 hz) {
	{ spi.ClockHz() } -> std::convertible_to<uint32>;
	{ spi.SetClock(hz).IsOk() } -> std::convertible_to<bool>;
	{ spi.SetClock(hz).Value() } -> std::convertible_to<uint32>;
};


// The plain SPI memory bus over an SPI adapter. Adapter is an SPIAdapter<...> of the port, or any class with Continuous, WriteArray
// and ReadArray. The adapter holds the chip select of its one chip, so each transaction is one chip-select window: the command
// bytes (opcode, address, mode bytes and dummy clocks), then the data.
//
// The plain bus carries single lines, with no double data rate, on one chip. A transaction with a wider line, or with double data
// rate, returns notSupported before a byte is sent. Dummy clocks are sent as 0xFF bytes, so the count must be a whole number of
// bytes (eight clocks); any other count returns notSupported.
//
// The clock of a transaction with a maxClockHz is the lower of the bus clock and that limit. The bus sets the limit before the
// window, outside it, and restores the bus clock after the window, on every path. A limit at or above the bus clock does not switch.
// The clock checked against the limit is the one the adapter reports it set. A limit the adapter cannot reach (its clock stays above
// the limit), a bus clock that is not known, and an adapter with no clock setter each return notSupported before a byte is sent.
//
//   SpiFlashBus<SPIAdapterF4> bus(spi1);
template<typename Adapter>
class SpiFlashBus : public IFlashBus {
private:
	static constexpr uint32 chipCount = 1;
	static constexpr std::size_t maxHeaderBytes = 40;   // Opcode, 4 address bytes, 4 mode bytes, and up to 31 dummy bytes.

	Adapter& adapter;


public:
	explicit SpiFlashBus(Adapter& spi) : adapter(spi) {
	}


	FlashLines MaxLines() const override {
		return FlashLines::single;
	}


	bool SupportsDtr() const override {
		return false;
	}


	uint32 ChipCount() const override {
		return chipCount;
	}


	// An adapter with a clock setter can limit the clock only when it can report its clock. An adapter whose ClockHz is 0 (unknown,
	// as on the ESP32 port) cannot check a limit, so it is treated as an adapter with no setter.
	bool CanLimitClock() const override {
		if constexpr (SpiClockAdapter<Adapter>) {
			return adapter.ClockHz() != 0;
		} else {
			return false;
		}
	}


	ResultStatus Command(const FlashTransaction& transaction) override {
		return Send(transaction, std::span<const uint8>());
	}


	ResultStatus Write(const FlashTransaction& transaction, std::span<const uint8> data) override {
		return Send(transaction, data);
	}


	ResultStatus Read(const FlashTransaction& transaction, std::span<uint8> data) override {
		ResultStatus status = Check(transaction);
		if (status != ResultStatus::ok) {
			return status;
		}

		return WithClock(transaction, [this, &transaction, &data]() -> ResultStatus {
			// Not value-initialized: BuildHeader writes the first count bytes, and only those are sent.
			std::array<uint8, maxHeaderBytes> header;
			uint32 count = BuildHeader(transaction, header);

			adapter.Continuous(true);
			ResultStatus windowStatus = adapter.WriteArray(header.data(), count);
			if (windowStatus == ResultStatus::ok && !data.empty()) {
				windowStatus = adapter.ReadArray(data.data(), static_cast<uint32>(data.size()));
			}
			adapter.Continuous(false);
			return windowStatus;
		});
	}


private:
	ResultStatus Send(const FlashTransaction& transaction, std::span<const uint8> data) {
		ResultStatus status = Check(transaction);
		if (status != ResultStatus::ok) {
			return status;
		}

		return WithClock(transaction, [this, &transaction, &data]() -> ResultStatus {
			// Not value-initialized: BuildHeader writes the first count bytes, and only those are sent.
			std::array<uint8, maxHeaderBytes> header;
			uint32 count = BuildHeader(transaction, header);

			adapter.Continuous(true);
			ResultStatus windowStatus = adapter.WriteArray(header.data(), count);
			if (windowStatus == ResultStatus::ok && !data.empty()) {
				windowStatus = adapter.WriteArray(data.data(), static_cast<uint32>(data.size()));
			}
			adapter.Continuous(false);
			return windowStatus;
		});
	}


	// Runs one chip-select window at the transaction's clock. The bus clock is set to the limit before the window and restored after
	// it, whatever the window returns. Without a limit the window runs at the bus clock.
	template<typename Window>
	ResultStatus WithClock(const FlashTransaction& transaction, const Window& window) {
		if (transaction.maxClockHz == 0) {
			return window();
		}

		uint32 restoreHz = 0;
		ResultStatus status = LimitClock(transaction.maxClockHz, restoreHz);
		if (status == ResultStatus::ok) {
			status = window();
		}

		return RestoreClock(status, restoreHz);
	}


	// Sets the clock to the limit when the bus clock is above it. restoreHz is the bus clock to return to, and it is zero when the clock
	// did not change. A port that set a clock above the limit has changed the clock, so restoreHz is set and the result is notSupported.
	ResultStatus LimitClock(uint32 limitHz, uint32& restoreHz) {
		restoreHz = 0;

		if constexpr (SpiClockAdapter<Adapter>) {
			uint32 busHz = adapter.ClockHz();
			if (busHz == 0) {
				return ResultStatus::notSupported;
			}

			if (limitHz >= busHz) {
				return ResultStatus::ok;
			}

			restoreHz = busHz;
			Result<uint32> set = adapter.SetClock(limitHz);
			if (!set.IsOk()) {
				return set.Error();
			}

			if (set.Value() > limitHz) {
				return ResultStatus::notSupported;
			}

			return ResultStatus::ok;
		} else {
			(void)limitHz;
			return ResultStatus::notSupported;
		}
	}


	// Returns the bus clock after a window. The window's status wins over a restore that succeeds; a failed restore is reported when the
	// window succeeded.
	ResultStatus RestoreClock(ResultStatus status, uint32 restoreHz) {
		if constexpr (SpiClockAdapter<Adapter>) {
			if (restoreHz == 0) {
				return status;
			}

			Result<uint32> restored = adapter.SetClock(restoreHz);
			if (status != ResultStatus::ok) {
				return status;
			}

			return restored.IsOk() ? ResultStatus::ok : restored.Error();
		} else {
			(void)restoreHz;
			return status;
		}
	}


	// The checks of a transaction, before any byte is sent.
	static ResultStatus Check(const FlashTransaction& transaction) {
		if (transaction.chip >= chipCount) {
			return ResultStatus::invalidParameter;
		}

		if (transaction.opcodeLines != FlashLines::single || transaction.addressLines != FlashLines::single ||
			transaction.alternateLines != FlashLines::single || transaction.dataLines != FlashLines::single || transaction.dtr) {
			return ResultStatus::notSupported;
		}

		if (transaction.addressBytes > 4) {
			return ResultStatus::invalidParameter;
		}

		// The address must fit its byte count. A 4-byte address fits every 32-bit value, so only the narrower widths are shifted.
		if (transaction.addressBytes < 4 && (transaction.address >> (8 * transaction.addressBytes)) != 0) {
			return ResultStatus::invalidParameter;
		}

		if (transaction.alternateBytes > 4) {
			return ResultStatus::invalidParameter;
		}

		if (transaction.dummyCycles % 8 != 0) {
			return ResultStatus::notSupported;
		}

		return ResultStatus::ok;
	}


	// Fills the command bytes of a transaction that Check accepted, and returns how many there are.
	static uint32 BuildHeader(const FlashTransaction& transaction, std::array<uint8, maxHeaderBytes>& header) {
		uint32 count = 0;

		header[count] = transaction.opcode;
		count++;

		for (uint32 index = 0; index < transaction.addressBytes; index++) {
			uint32 shift = 8 * (static_cast<uint32>(transaction.addressBytes) - 1 - index);
			header[count] = static_cast<uint8>(transaction.address >> shift);
			count++;
		}

		for (uint32 index = 0; index < transaction.alternateBytes; index++) {
			uint32 shift = 24 - 8 * index;
			header[count] = static_cast<uint8>(transaction.alternate >> shift);
			count++;
		}

		uint32 dummyBytes = static_cast<uint32>(transaction.dummyCycles) / 8;
		for (uint32 index = 0; index < dummyBytes; index++) {
			header[count] = 0xFF;
			count++;

			// A compiler fence only: without it the compiler turns this fill into a memset call, which costs more than the bytes it writes.
			std::atomic_signal_fence(std::memory_order_seq_cst);
		}

		return count;
	}
};
