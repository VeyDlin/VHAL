#include <DemoLedStrip/DemoLedStrip.h>
#include <Adapter/Port/ESP32/Common/RmtAdapterESP.h>
#include <Drivers/Led/WS2812B_SK6812/RmtLedTransport.h>
#include <Drivers/Led/WS2812B_SK6812/WS2812B.h>
#include <Utilities/Data/Colors/URgb.h>
#include <Utilities/Result/ResultStatus.h>
#include "sdkconfig.h"


namespace DemoLedStrip {
namespace {


constexpr uint32 pixelCount = 4U;
constexpr uint32 stepMs = 200U;
constexpr uint32 haltDelayMs = 1000U;
constexpr uint32 pollMs = 1U;
constexpr uint32 pollLimit = 1000U;
constexpr Colors::URgb litColor{ 16, 0, 8 };


ARmt pulses;
RmtLedTransport<ARmt> transport(pulses);
WS2812B<pixelCount, LedOrder::Grb, RmtLedTransport<ARmt>> strip(transport);


Console& Out() {
	return System::console;
}


void Halt() {
	while (true) {
		System::DelayMs(haltDelayMs);
	}
}


// Waits for the frame to end, for at most pollLimit polls of pollMs. A frame of four pixels lasts well under a millisecond.
void WaitForFrame() {
	for (uint32 poll = 0U; poll < pollLimit && strip.IsBusy(); poll++) {
		System::DelayMs(pollMs);
	}
}


}


void Run() {
	// The console goes to UART0, as in the other demos.
	Bsp::consoleSerial.SetParameters({
		.baudRate = 115200
	});
	System::SetWriteHandler([](const char* text, size_t length) {
		Bsp::consoleSerial.WriteArray(reinterpret_cast<const uint8*>(text), static_cast<uint32>(length));
	});
	Out() << "LED strip demo" << Console::endl;

	RmtAdapter::Parameters parameters;
	parameters.pin = CONFIG_VHAL_DEMO_LED_STRIP_PIN;
	parameters.timing = RmtLedTransport<ARmt>::Timing();

	ResultStatus status = pulses.SetParameters(parameters);
	if (status != ResultStatus::ok) {
		Out() << "RMT channel: status " << static_cast<uint32>(status) << Console::endl;
		Halt();
	}

	uint32 lit = 0U;
	while (true) {
		strip.Clear();
		status = strip.SetPixel(lit, litColor);
		if (status != ResultStatus::ok) {
			Out() << "Pixel: status " << static_cast<uint32>(status) << Console::endl;
			Halt();
		}

		status = strip.Show();
		if (status != ResultStatus::ok) {
			Out() << "Show: status " << static_cast<uint32>(status) << Console::endl;
			Halt();
		}

		WaitForFrame();
		System::DelayMs(stepMs);
		lit = (lit + 1U) % pixelCount;
	}
}


}
