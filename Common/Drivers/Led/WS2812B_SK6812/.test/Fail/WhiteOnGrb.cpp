// expect: SetPixel
#include <Drivers/Led/WS2812B_SK6812/WS2812B.h>
#include <Utilities/Data/Colors/URgb.h>

struct RecordingTransport {
	ResultStatus Send(std::span<const uint8> bytes);
	bool IsBusy();
};

RecordingTransport transport;
WS2812B<1U, LedOrder::Grb, RecordingTransport> strip(transport);

ResultStatus whiteOnThreeBytes = strip.SetPixel(0U, Colors::URgb{ 1, 2, 3 }, 4U);
