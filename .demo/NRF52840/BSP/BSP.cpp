#include <BSP.h>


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


GPIOAdapterNRF52 BSP::flashChipSelect(flashChipSelectPin);
SPIAdapterNRF52 BSP::flashSpi(NRF_SPIM3, SPIAdapterNRF52::Pins{ .sck = flashSckPin, .mosi = flashMosiPin, .miso = flashMisoPin });
GPIOAdapterNRF52 BSP::railEnable(railEnablePin);


ResultStatus BSP::Init() {
	System::Init();

	railEnable.SetParameters({ .mode = GPIOAdapterNRF52::Mode::Output });
	railEnable.Set();
	System::DelayMs(railSettleMs);

	return ResultStatus::ok;
}
