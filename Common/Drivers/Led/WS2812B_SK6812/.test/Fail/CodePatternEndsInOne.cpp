// expect: must end in 0
#include <Drivers/Led/WS2812B_SK6812/SpiLedTransport.h>

struct SpiStub {
};

inline constexpr SpiLedCode endsInOne{ 3U, 0b101U, 0b110U, 2105264U, 2857142U, 300U };

static_assert(sizeof(SpiLedTransport<SpiStub, 1U, endsInOne>) > 0U);
