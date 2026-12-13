#include <Bsp.h>


namespace {


// The wiring of the demo (see BSP.h).
constexpr uint8 flashChipSelectPin = 2;
constexpr uint32 flashSckPin = 47;
constexpr uint32 flashMosiPin = 43;
constexpr uint32 flashMisoPin = 45;
constexpr uint8 railEnablePin = 13;

// The time the rail needs after it is switched on. The module's flash is not used before it has passed.
constexpr uint32 railSettleMs = 10;


}


GpioAdapterNRF52 Bsp::flashChipSelect(flashChipSelectPin);
SpiAdapterNRF52 Bsp::flashSpi(NRF_SPIM3, SpiAdapterNRF52::Pins{ .sck = flashSckPin, .mosi = flashMosiPin, .miso = flashMisoPin });
GpioAdapterNRF52 Bsp::railEnable(railEnablePin);


ResultStatus Bsp::Init() {
	System::Init();

	railEnable.SetParameters({ .mode = GpioAdapterNRF52::Mode::Output });
	railEnable.Set();
	System::DelayMs(railSettleMs);

	return ResultStatus::ok;
}
