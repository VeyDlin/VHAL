#include <DemoPsram/PsramTest.h>
#include <Adapter/Port/STM32/F4/GPIOAdapterF4.h>
#include <Adapter/Port/STM32/F4/SPIAdapterF4.h>
#include <Drivers/Interface/FlashBus/SpiFlashBus.h>
#include <Drivers/Memory/PSRAM/IC/APS6404L.h>
#include <Drivers/Memory/PSRAM/SpiPsram.h>
#include <array>
#include <cstddef>
#include <span>


namespace DemoPsram {
	namespace {
		// SPI1 is on APB2, which the BSP runs at 96 MHz. The prescaler /4 gives 24 MHz, the fastest clock at or below the 33 MHz Read
		// ID limit that the F411 can divide from 96 MHz.
		constexpr uint32 BusClockHz = 96'000'000;
		constexpr uint32 SpiMaxHz = 24'000'000;
		constexpr uint32 RawSlowMaxHz = 6'000'000;
		constexpr uint8 SpiAlternate = 5;
		constexpr uint32 PatternAddress = 0x3F0;
		constexpr uint32 TopAddress = 0x7FFF00;
		constexpr std::size_t PatternBytes = 4096;
		constexpr std::size_t TopBytes = 256;
		constexpr uint32 PatternMultiplier = 37;
		constexpr uint32 PatternIncrement = 11;
		// The PSRAM's standard-grade CE# low maximum. The Init ID window and the pattern use the default 3 us; the full EID is read
		// by a separate Identify, which needs 8 us at 24 MHz.
		constexpr uint32 FullIdCeMaxUs = 8;
		constexpr std::size_t InitIdBytes = 3;
		constexpr std::size_t FullIdBytes = 8;

		AGPIO chipSelect(GPIOA, 4);
		SPIAdapterF4 spi(SPI1, BusClockHz);

		// The flash bus adapter: the SPI adapter holds its chip-select window, and this wrapper drives the PSRAM's chip select on PA4.
		class PsramSpiAdapter {
		private:
			SPIAdapterF4& spi;
			AGPIO& chipSelect;


		public:
			PsramSpiAdapter(SPIAdapterF4& adapter, AGPIO& pin) : spi(adapter), chipSelect(pin) {
			}


			void Continuous(bool enable) {
				if (enable) {
					spi.Continuous(true);
					chipSelect.SetState(false);
					return;
				}

				chipSelect.SetState(true);
				spi.Continuous(false);
			}


			template<typename DataType>
			ResultStatus WriteArray(const DataType* buffer, uint32 size) {
				return spi.WriteArray(buffer, size);
			}


			template<typename DataType>
			ResultStatus ReadArray(DataType* buffer, uint32 size) {
				return spi.ReadArray(buffer, size);
			}
		};

		PsramSpiAdapter spiAdapter(spi, chipSelect);
		SpiFlashBus<PsramSpiAdapter> bus(spiAdapter);
		std::array<uint8, PatternBytes> pattern{};
		std::array<uint8, PatternBytes> readback{};


		void WriteHexByte(Print& out, uint8 value) {
			if (value < 0x10) {
				out.Write("0");
			}

			out.Write(value, Print::Format::Hex);
		}


		void WriteHexBytes(Print& out, const uint8* bytes, std::size_t count) {
			for (std::size_t index = 0; index < count; index++) {
				if (index != 0) {
					out.Write(" ");
				}
				WriteHexByte(out, bytes[index]);
			}
		}


		void WriteStatus(Print& out, ResultStatus status) {
			out.Write("0x");
			out.Write(static_cast<uint32>(status), Print::Format::Hex);
		}


		ResultStatus Fail(Print& out, const char* what, ResultStatus status) {
			out.Write("psram FAIL: ");
			out.Write(what);
			WriteStatus(out, status);
			out.Line();
			return ResultStatus::ok;
		}


		ResultStatus FailAt(Print& out, uint32 address, uint8 expected, uint8 actual) {
			out.Write("psram FAIL at 0x");
			out.Write(address, Print::Format::Hex);
			out.Write(" expected 0x");
			WriteHexByte(out, expected);
			out.Write(" actual 0x");
			WriteHexByte(out, actual);
			out.Line();
			return ResultStatus::ok;
		}


		ResultStatus SetAlternate(uint8 pin) {
			return AGPIO::AlternateInit({
				.port = GPIOA,
				.pin = pin,
				.alternate = SpiAlternate,
				.pull = AGPIO::Pull::None,
				.speed = AGPIO::Speed::VeryHigh
			});
		}


		// Sets the adapter's clock from the requested maximum. Returns the clock the prescaler gives.
		ResultStatus SetSpiClock(uint32 maxSpeedHz, uint32& clockHz) {
			SPIAdapterF4::Parameters parameters;
			parameters.maxSpeedHz = maxSpeedHz;
			Result<uint32> result = spi.SetParameters(parameters);
			if (!result.IsOk()) {
				return result.Error();
			}

			clockHz = result.Value();
			return ResultStatus::ok;
		}


		// Enables SPI1, its three alternate pins and the chip select, and sets the fast clock.
		ResultStatus ConfigureSpi(uint32& clockHz) {
			LL_APB2_GRP1_EnableClock(LL_APB2_GRP1_PERIPH_SPI1);

			ResultStatus status = SetAlternate(5);
			if (status != ResultStatus::ok) {
				return status;
			}
			status = SetAlternate(6);
			if (status != ResultStatus::ok) {
				return status;
			}
			status = SetAlternate(7);
			if (status != ResultStatus::ok) {
				return status;
			}

			status = chipSelect.SetParameters({
				.mode = AGPIO::Mode::Output,
				.pull = AGPIO::Pull::None,
				.speed = AGPIO::Speed::Medium
			});
			if (status != ResultStatus::ok) {
				return status;
			}
			chipSelect.SetState(true);

			return SetSpiClock(SpiMaxHz, clockHz);
		}


		void PrintRegisters(Print& out) {
			out.Write("psram cr1 0x");
			out.Write(SPI1->CR1, Print::Format::Hex);
			out.Write(" sr 0x");
			out.Write(SPI1->SR, Print::Format::Hex);
			out.Line();
		}


		// A direct 9Fh read with a 24-bit address and three data bytes, at the given clock, before the driver initialises. It shows
		// the raw bytes of the ID window without the driver's check.
		ResultStatus ReadRawId(Print& out, uint32 maxSpeedHz) {
			uint32 clockHz = 0;
			ResultStatus status = SetSpiClock(maxSpeedHz, clockHz);
			if (status != ResultStatus::ok) {
				return Fail(out, "spi clock ", status);
			}

			out.Write("psram raw ");
			out.Write(clockHz);
			out.Write(" ");
			std::array<uint8, InitIdBytes> id{};
			FlashTransaction transaction;
			transaction.opcode = 0x9F;
			transaction.addressBytes = 3;
			transaction.address = 0;
			status = bus.Read(transaction, std::span<uint8>(id));
			if (status == ResultStatus::ok) {
				WriteHexBytes(out, id.data(), InitIdBytes);
				out.Line();
			} else {
				out.Write("read ");
				WriteStatus(out, status);
				out.Line();
			}

			return ResultStatus::ok;
		}


		// The 4 KiB pattern over the page edges. Returns ok when every byte reads back; otherwise it prints the first mismatch.
		ResultStatus CheckPattern(Print& out, SpiPsram& psram) {
			for (std::size_t index = 0; index < PatternBytes; index++) {
				pattern[index] = static_cast<uint8>((index * PatternMultiplier + PatternIncrement) & 0xFFu);
			}

			ResultStatus status = psram.Write(PatternAddress, std::span<const uint8>(pattern));
			if (status != ResultStatus::ok) {
				return Fail(out, "write 4 KiB ", status);
			}

			status = psram.Read(PatternAddress, std::span<uint8>(readback));
			if (status != ResultStatus::ok) {
				return Fail(out, "read 4 KiB ", status);
			}

			for (std::size_t index = 0; index < PatternBytes; index++) {
				if (readback[index] != pattern[index]) {
					return FailAt(out, PatternAddress + static_cast<uint32>(index), pattern[index], readback[index]);
				}
			}

			out.WriteLine("psram 4 KiB at 0x3F0: PASS");
			return ResultStatus::ok;
		}


		// The last full page. Returns ok when every byte reads back; otherwise it prints the first mismatch.
		ResultStatus CheckTopPage(Print& out, SpiPsram& psram) {
			ResultStatus status = psram.Write(TopAddress, std::span<const uint8>(pattern.data(), TopBytes));
			if (status != ResultStatus::ok) {
				return Fail(out, "write top page ", status);
			}

			status = psram.Read(TopAddress, std::span<uint8>(readback.data(), TopBytes));
			if (status != ResultStatus::ok) {
				return Fail(out, "read top page ", status);
			}

			for (std::size_t index = 0; index < TopBytes; index++) {
				if (readback[index] != pattern[index]) {
					return FailAt(out, TopAddress + static_cast<uint32>(index), pattern[index], readback[index]);
				}
			}

			out.WriteLine("psram top 256 at 0x7FFF00: PASS");
			return ResultStatus::ok;
		}
	}


	ResultStatus Run(Print& out) {
		uint32 clockHz = 0;
		ResultStatus status = ConfigureSpi(clockHz);
		if (status != ResultStatus::ok) {
			return Fail(out, "spi ", status);
		}

		out.Write("psram clk ");
		out.WriteLine(clockHz);
		PrintRegisters(out);

		status = ReadRawId(out, SpiMaxHz);
		if (status != ResultStatus::ok) {
			return status;
		}
		status = ReadRawId(out, RawSlowMaxHz);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = SetSpiClock(SpiMaxHz, clockHz);
		if (status != ResultStatus::ok) {
			return Fail(out, "spi clock ", status);
		}

		SpiPsram::Config config;
		config.part = &SpiPsramIC::APS6404L;
		config.clockHz = clockHz;
		SpiPsram psram(bus, config);

		status = psram.Init();
		out.Write("psram init ");
		WriteStatus(out, status);
		out.Line();
		if (status != ResultStatus::ok) {
			out.Write("psram init id ");
			WriteHexBytes(out, psram.GetIdentity().id.data(), InitIdBytes);
			out.Line();
			return Fail(out, "init ", status);
		}

		out.Write("psram id ");
		WriteHexBytes(out, psram.GetIdentity().id.data(), InitIdBytes);
		out.Line();
		out.Write("psram capacity ");
		out.WriteLine(psram.GetCapacity());

		SpiPsram::Config fullConfig = config;
		fullConfig.ceMaxUs = FullIdCeMaxUs;
		SpiPsram fullId(bus, fullConfig);
		SpiPsramIdentity identity;
		status = fullId.Identify(identity);
		if (status == ResultStatus::ok) {
			out.Write("psram eid ");
			WriteHexBytes(out, identity.id.data(), FullIdBytes);
			out.Line();
		} else {
			out.Write("psram eid unavailable ");
			WriteStatus(out, status);
			out.Line();
		}

		status = CheckPattern(out, psram);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = CheckTopPage(out, psram);
		if (status != ResultStatus::ok) {
			return status;
		}

		out.WriteLine("psram PASS");
		return ResultStatus::ok;
	}
}
