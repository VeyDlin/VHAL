#include <DemoVubPsram/Storage/PsramStorage.h>
#include <Adapter/Port/STM32/F4/GPIOAdapterF4.h>
#include <Adapter/Port/STM32/F4/SPIAdapterF4.h>
#include <Drivers/Bus/FlashBus/SpiFlashBus.h>
#include <Drivers/Memory/PSRAM/IC/APS6404L.h>
#include <Drivers/Memory/PSRAM/SpiPsram.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <span>


namespace DemoVubPsram {
	namespace {
		// SPI1 is on APB2, which the BSP runs at 96 MHz. The data runs at 48 MHz (prescaler /2), the clock the part's data transfers use. The
		// Read ID limit is 33 MHz, so the bus lowers the clock to 24 MHz for each ID read and restores 48 MHz after it.
		constexpr uint32 BusClockHz = 96'000'000;
		constexpr uint32 SpiMaxHz = 48'000'000;
		constexpr uint8 SpiAlternate = 5;
		constexpr uint8 ChipSelectPin = 4;
		constexpr uint8 ClockPin = 5;
		constexpr uint8 MisoPin = 6;
		constexpr uint8 MosiPin = 7;


		// The part's CE# low maximum is the default 3 us: it fits both grades of the part and the 48 MHz window.
		constexpr SpiPsram::Config PsramConfig{
			.part = &SpiPsramIC::APS6404L,
			.clockHz = SpiMaxHz
		};


		AGPIO chipSelect(GPIOA, ChipSelectPin);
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


			// The clock calls let the bus lower the clock for the Read ID and restore it after (IFlashBus clock limit).
			uint32 ClockHz() const {
				return spi.ClockHz();
			}


			Result<uint32> SetClock(uint32 maxSpeedHz) {
				return spi.SetClock(maxSpeedHz);
			}
		};


		PsramSpiAdapter spiAdapter(spi, chipSelect);
		SpiFlashBus<PsramSpiAdapter> bus(spiAdapter);
		SpiPsram psram(bus, PsramConfig);
		ResultStatus initializationStatus = ResultStatus::notReady;


		ResultStatus SetAlternate(uint8 pin) {
			return AGPIO::AlternateInit({
				.port = GPIOA,
				.pin = pin,
				.alternate = SpiAlternate,
				.pull = AGPIO::Pull::None,
				.speed = AGPIO::Speed::VeryHigh
			});
		}


		// Enables SPI1, its three alternate pins and the chip select, and sets the data clock. The clock must be the one the configuration names.
		ResultStatus ConfigureBus() {
			LL_APB2_GRP1_EnableClock(LL_APB2_GRP1_PERIPH_SPI1);

			ResultStatus status = SetAlternate(ClockPin);
			if (status != ResultStatus::ok) {
				return status;
			}

			status = SetAlternate(MisoPin);
			if (status != ResultStatus::ok) {
				return status;
			}

			status = SetAlternate(MosiPin);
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

			SPIAdapterF4::Parameters parameters;
			parameters.maxSpeedHz = SpiMaxHz;
			Result<uint32> result = spi.SetParameters(parameters);
			if (result.IsErr()) {
				return result.Error();
			}

			return result.Value() == SpiMaxHz ? ResultStatus::ok : ResultStatus::notReady;
		}
	}


	ResultStatus InitializePsram() {
		ResultStatus status = ConfigureBus();
		if (status == ResultStatus::ok) {
			status = psram.Init();
		}

		initializationStatus = status;
		return status;
	}


	ResultStatus PsramInitializationStatus() {
		return initializationStatus;
	}


	SpiPsram& GetPsram() {
		return psram;
	}
}
