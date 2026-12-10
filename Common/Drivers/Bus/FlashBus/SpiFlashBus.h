#pragma once
#include <Drivers/Bus/FlashBus/IFlashBus.h>
#include <Utilities/Result/Result.h>
#include <array>
#include <atomic>
#include <concepts>
#include <cstddef>
#include <span>
#include <Utilities/Buffer/CopyBytes.h>


// An adapter that can set its clock: ClockHz reports the clock it runs at (zero when unknown), and SetClock sets the fastest clock at
// or below a limit and returns the clock it set. Every SPIAdapter of the port has both.
template<typename Adapter>
concept SpiClockAdapter = requires(Adapter& spi, uint32 hz) {
	{ spi.ClockHz() } -> std::convertible_to<uint32>;
	{ spi.SetClock(hz).IsOk() } -> std::convertible_to<bool>;
	{ spi.SetClock(hz).Value() } -> std::convertible_to<uint32>;
};


// An adapter that can run a chip-select window as one full-duplex transfer: ArmWriteRead starts the transfer's DMA before chip select
// falls, WriteReadWindow runs it with its chip select, and DisarmWriteRead ends it after chip select rises.
template<typename Adapter>
concept WindowDmaAdapter = requires(Adapter& spi, uint8* transmit, uint8* receive, uint32 size) {
	{ spi.ArmWriteRead(transmit, receive, size) } -> std::convertible_to<ResultStatus>;
	{ spi.WriteReadWindow(transmit, receive, size) } -> std::convertible_to<ResultStatus>;
	{ spi.DisarmWriteRead() } -> std::convertible_to<ResultStatus>;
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

	// The scratch of a full-duplex window: the header and the 0xFF clocks it sends, and the bytes it receives. A window whose header and
	// data do not fit here goes out as the separate header and data transfers.
	static constexpr std::size_t windowScratchBytes = 64;

	Adapter& adapter;
	bool fullDuplexWindow = false;
	std::array<uint8, windowScratchBytes> windowTransmit{};
	alignas(4) std::array<uint8, windowScratchBytes> windowReceive{};
	std::size_t windowHeaderWritten = 0;


public:
	// With fullDuplex set, and an adapter that has the window calls, a read that fits the scratch is one full-duplex window. Without it the
	// bus keeps the separate header and data transfers, so a bus shared with a device that needs them (the NOR flash) is unchanged.
	explicit SpiFlashBus(Adapter& spi, bool fullDuplex = false) : adapter(spi), fullDuplexWindow(fullDuplex) {
		windowTransmit.fill(0xFF);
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

		if constexpr (WindowDmaAdapter<Adapter>) {
			if (fullDuplexWindow && WindowFits(transaction, data.size())) {
				return ReadWindow(transaction, data);
			}
		}

		return WithClock(transaction, [this, &transaction, &data]() -> ResultStatus {
			// Not value-initialized: BuildHeader writes the first count bytes, and only those are sent.
			std::array<uint8, maxHeaderBytes> header;
			uint32 count = BuildHeader(transaction, header.data());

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
			uint32 count = BuildHeader(transaction, header.data());

			adapter.Continuous(true);
			ResultStatus windowStatus = adapter.WriteArray(header.data(), count);
			if (windowStatus == ResultStatus::ok && !data.empty()) {
				windowStatus = adapter.WriteArray(data.data(), static_cast<uint32>(data.size()));
			}
			adapter.Continuous(false);
			return windowStatus;
		});
	}


	// Whether the header and the data of a read fit the window scratch: the opcode, the address, the mode bytes and the dummy bytes, then the data.
	static bool WindowFits(const FlashTransaction& transaction, std::size_t dataBytes) {
		// Up to three more bytes come before the header, so the data can start where the caller's buffer does modulo four (ReceiveOffset).
		return WindowHeaderBytes(transaction) + dataBytes + 3u <= windowScratchBytes;
	}


	// Writes the header of the transaction into the transmit scratch. The 0xFF clocks after it are set once, in the constructor, so only
	// the header bytes are written here, and the bytes that a longer earlier header covered are set back to 0xFF. Returns the header's
	// byte count. It runs before the window is armed, so it is outside chip select.
	uint32 BuildWindowTransmit(const FlashTransaction& transaction) {
		uint32 count = BuildHeader(transaction, windowTransmit.data());
		if (count < windowHeaderWritten) {
			FillClocks(windowTransmit.data(), count, windowHeaderWritten);
		}

		windowHeaderWritten = count;
		return count;
	}


	// Sets the bytes from first up to last to 0xFF, the clocks of the window. A loop of its own, which GCC keeps out of a memset call on the
	// window path (the same attribute as CopyBytes).
#if defined(__GNUC__) && !defined(__clang__)
	[[gnu::noinline, gnu::optimize("no-tree-loop-distribute-patterns")]]
#else
	[[gnu::noinline]]
#endif
	static void FillClocks(uint8* bytes, std::size_t first, std::size_t last) {
		for (std::size_t index = first; index < last; index++) {
			bytes[index] = 0xFF;
		}
	}


	// The offset into the receive scratch where the window's header starts. The data then starts at the same offset modulo four as the
	// caller's buffer, so the copy-out moves whole words whatever the alignment of the caller's buffer.
	static std::size_t ReceiveOffset(const uint8* dataBuffer, std::size_t headerBytes) {
		std::size_t misalignment = static_cast<std::size_t>(reinterpret_cast<std::uintptr_t>(dataBuffer) & 3u);
		return (misalignment + 4u - (headerBytes & 3u)) & 3u;
	}


	// One chip-select window as one full-duplex transfer. The adapter is armed before chip select falls, so the stream start is not inside the
	// window. The window's WriteReadWindow moves the header and the 0xFF clocks, and the data is copied out after the header. The disarm follows
	// the release of chip select. The status of the first failed step is returned, and chip select is released in every case after it rose.
	ResultStatus ReadWindow(const FlashTransaction& transaction, std::span<uint8> data) {
		std::size_t headerBytes = WindowHeaderBytes(transaction);
		return WithClock(transaction, [this, &transaction, &data, headerBytes]() -> ResultStatus {
			std::size_t windowBytes = headerBytes + data.size();
			BuildWindowTransmit(transaction);
			uint32 bytes = static_cast<uint32>(windowBytes);
			uint8* receive = windowReceive.data() + ReceiveOffset(data.data(), headerBytes);
			ResultStatus status = adapter.ArmWriteRead(windowTransmit.data(), receive, bytes);
			if (status != ResultStatus::ok) {
				return status;
			}

			status = adapter.WriteReadWindow(windowTransmit.data(), receive, bytes);

			ResultStatus disarmStatus = adapter.DisarmWriteRead();
			if (status != ResultStatus::ok) {
				return status;
			}

			if (disarmStatus != ResultStatus::ok) {
				return disarmStatus;
			}

			CopyBytes(data.data(), windowReceive.data() + ReceiveOffset(data.data(), headerBytes) + headerBytes, data.size());

			return ResultStatus::ok;
		});
	}


	static std::size_t WindowHeaderBytes(const FlashTransaction& transaction) {
		return 1u + static_cast<std::size_t>(transaction.addressBytes) + static_cast<std::size_t>(transaction.alternateBytes) +
			static_cast<std::size_t>(transaction.dummyCycles) / 8u;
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
	// The header is written at header, which holds maxHeaderBytes. The window writes it straight into its transmit scratch.
	static uint32 BuildHeader(const FlashTransaction& transaction, uint8* header) {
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
