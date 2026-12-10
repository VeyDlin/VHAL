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


		// The board's part is marked ESP-PSRAM64H, whose CE# low maximum is 8 us (Espressif ESP-PSRAM64/64H datasheet, 10.5
		// Table 10-5). A board with the 105 C grade of the APS6404L (3 us) keeps the driver's default instead.
		constexpr SpiPsram::Config PsramConfig{
			.part = &SpiPsramIC::APS6404L,
			.clockHz = SpiMaxHz,
			.ceMaxUs = 8,
			// The window's time outside its bits on this board, in nanoseconds (chip-select steps and the window tail). Set from the board.
			.windowOverheadNs = 1100
		};


		AGPIO chipSelect(GPIOA, ChipSelectPin);
		SPIAdapterF4 spi(SPI1, BusClockHz);

		// The two DMA2 streams of SPI1 (RM0383 Table 28, channel 3): stream 0 receives, stream 3 transmits.
		ADMA receiveStream(DMA2, 0);
		ADMA transmitStream(DMA2, 3);


		// The flash bus adapter: the SPI adapter holds its chip-select window, and this wrapper drives the PSRAM's chip select on PA4.
		class PsramSpiAdapter {
		private:
			SPIAdapterF4& spi;
			AGPIO& chipSelect;


		public:
			PsramSpiAdapter(SPIAdapterF4& adapter, AGPIO& pin) : spi(adapter), chipSelect(pin) {
				spi.SetWindowChipSelect(&chipSelect);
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


			// The window's transfer. The SPI drives the chip select of the window itself, on the pin given at construction.
			ResultStatus WriteReadWindow(uint8* transmit, uint8* receive, uint32 size) {
				return spi.WriteReadWindow(transmit, receive, size);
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


			// The window calls of the bus: the streams are armed before chip select falls, the window runs inside it, and the requests are
			// cleared after it rises (SpiFlashBus, WindowDmaAdapter).
			ResultStatus ArmWriteRead(uint8* transmit, uint8* receive, uint32 size) {
				return spi.ArmWriteRead(transmit, receive, size);
			}


			ResultStatus WriteReadArray(uint8* transmit, uint8* receive, uint32 size) {
				return spi.WriteReadArray(transmit, receive, size);
			}


			ResultStatus DisarmWriteRead() {
				return spi.DisarmWriteRead();
			}
		};


		PsramSpiAdapter spiAdapter(spi, chipSelect);
		SpiFlashBus<PsramSpiAdapter> bus(spiAdapter, true);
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

			if (result.Value() != SpiMaxHz) {
				return ResultStatus::notReady;
			}

			// The streams are configured here, after the DMA clock the BSP enabled.
			return spi.SetDMA(&transmitStream, &receiveStream, ADMA::Peripheral::Channel3);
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
