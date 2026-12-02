#pragma once
#include <Drivers/Interface/FlashBus/IFlashBus.h>
#include <array>
#include <cstddef>
#include <span>


// The plain SPI memory bus over an SPI adapter. Adapter is an SPIAdapter<...> of the port, or any class with Continuous, WriteArray
// and ReadArray. The adapter holds the chip select of its one chip, so each transaction is one chip-select window: the command
// bytes (opcode, address, mode bytes and dummy clocks), then the data.
//
// The plain bus carries single lines, with no double data rate, on one chip. A transaction with a wider line, or with double data
// rate, returns notSupported before a byte is sent. Dummy clocks are sent as 0xFF bytes, so the count must be a whole number of
// bytes (eight clocks); any other count returns notSupported.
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

		std::array<uint8, maxHeaderBytes> header{};
		uint32 count = BuildHeader(transaction, header);

		adapter.Continuous(true);
		status = adapter.WriteArray(header.data(), count);
		if (status == ResultStatus::ok && !data.empty()) {
			status = adapter.ReadArray(data.data(), static_cast<uint32>(data.size()));
		}
		adapter.Continuous(false);
		return status;
	}


private:
	ResultStatus Send(const FlashTransaction& transaction, std::span<const uint8> data) {
		ResultStatus status = Check(transaction);
		if (status != ResultStatus::ok) {
			return status;
		}

		std::array<uint8, maxHeaderBytes> header{};
		uint32 count = BuildHeader(transaction, header);

		adapter.Continuous(true);
		status = adapter.WriteArray(header.data(), count);
		if (status == ResultStatus::ok && !data.empty()) {
			status = adapter.WriteArray(data.data(), static_cast<uint32>(data.size()));
		}
		adapter.Continuous(false);
		return status;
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

		if (transaction.addressBytes != 0 && transaction.addressBytes != 3 && transaction.addressBytes != 4) {
			return ResultStatus::invalidParameter;
		}

		if (transaction.addressBytes == 0 && transaction.address != 0) {
			return ResultStatus::invalidParameter;
		}

		if (transaction.addressBytes == 3 && (transaction.address >> 24) != 0) {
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
		}

		return count;
	}
};
