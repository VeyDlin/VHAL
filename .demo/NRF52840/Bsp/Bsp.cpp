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

// The result of the last Init(). Application reads it through GetInitStatus() and stops when it is not ok.
ResultStatus initStatus = ResultStatus::noInit;

#if defined(VHAL_BENCH_USB) || defined(VHAL_RING_STORE_DOWNLOAD)
// The interrupt priorities of the USB device (USBD) and of the POWER events of the supply (POWER_CLOCK). Zero is the most urgent. The
// USB interrupt is served first; the supply events are rare.
constexpr uint32 usbInterruptPriority = 2;
constexpr uint32 powerClockInterruptPriority = 3;

// The endpoint numbers the USB bench uses: 0 (control), 1 (bulk IN 0x81) and 2 (bulk OUT 0x02). Four is the default of the adapter.
constexpr uint8 usbEndpointCount = 4;
#endif

#if defined(VHAL_NRF52_USBD_PPI_CHAIN)
// The PPI channel of the IN chain of the USB adapter (UsbDeviceAdapterNRF52.h). The demos use no other PPI channel.
constexpr uint8 usbInChainPpiChannel = 0;
#endif


}


GpioAdapterNRF52 Bsp::flashChipSelect(flashChipSelectPin);
SpiAdapterNRF52 Bsp::flashSpi(NRF_SPIM3, SpiAdapterNRF52::Pins{ .sck = flashSckPin, .mosi = flashMosiPin, .miso = flashMisoPin });
GpioAdapterNRF52 Bsp::railEnable(railEnablePin);
#if defined(VHAL_BENCH_USB) || defined(VHAL_RING_STORE_DOWNLOAD)
AUsb Bsp::usbAdapter;
#endif


ResultStatus Bsp::Init() {
	System::Init();

	railEnable.SetParameters({ .mode = GpioAdapterNRF52::Mode::Output });
	railEnable.Set();
	System::DelayMs(railSettleMs);

	initStatus = ResultStatus::ok;
	return initStatus;
}


ResultStatus Bsp::GetInitStatus() {
	return initStatus;
}


#if defined(VHAL_BENCH_USB) || defined(VHAL_RING_STORE_DOWNLOAD)
ResultStatus Bsp::InitUsb() {
	NVIC_SetPriority(USBD_IRQn, usbInterruptPriority);
	NVIC_SetPriority(POWER_CLOCK_IRQn, powerClockInterruptPriority);

	// The lines are enabled after SetParameters(): the adapter's Initialization() clears the pending bits, and an event raised during it
	// would be served by the handler before the adapter is ready.
#if defined(VHAL_NRF52_USBD_PPI_CHAIN)
	ResultStatus chainStatus = usbAdapter.SetInChainChannel(usbInChainPpiChannel);
	if (chainStatus != ResultStatus::ok) {
		return chainStatus;
	}
#endif

	UsbDeviceAdapterNRF52::Parameters parameters;
	parameters.endpointCount = usbEndpointCount;
	ResultStatus status = usbAdapter.SetParameters(parameters);
	if (status != ResultStatus::ok) {
		return status;
	}

	NVIC_EnableIRQ(USBD_IRQn);
	NVIC_EnableIRQ(POWER_CLOCK_IRQn);
	return ResultStatus::ok;
}
#endif
