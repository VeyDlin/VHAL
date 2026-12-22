// expect: LedStripTransport
#include <Drivers/Led/WS2812B_SK6812/WS2812B.h>

struct SendOnly {
	ResultStatus Send(std::span<const uint8> bytes);
};

SendOnly transport;
WS2812B<1U, LedOrder::Grb, SendOnly> strip(transport);
