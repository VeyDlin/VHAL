#include "FakeLedTransports.h"
#include <Drivers/Led/WS2812B_SK6812/RmtLedTransport.h>
#include <VhalCheck.h>


// Host test of the RMT transport over the fake RMT adapter: the bytes are handed over unchanged, and IsBusy follows the adapter.


namespace {


void TestRmtTransport() {
	FakeRmtAdapter rmt;
	RmtLedTransport<FakeRmtAdapter> transport(rmt);

	const uint8 frame[] = { 0x12, 0x34, 0x56 };
	VHAL_CHECK_EQ(transport.Send(std::span<const uint8>(frame)), ResultStatus::ok);
	VHAL_CHECK_EQ(rmt.transmitCount, 1U);
	VHAL_CHECK_EQ(rmt.received.size(), 3U);
	if (rmt.received.size() == 3U) {
		VHAL_CHECK_EQ(rmt.received[0], 0x12U);
		VHAL_CHECK_EQ(rmt.received[1], 0x34U);
		VHAL_CHECK_EQ(rmt.received[2], 0x56U);
	}

	VHAL_CHECK(transport.IsBusy());
	VHAL_CHECK_EQ(transport.Send(std::span<const uint8>(frame)), ResultStatus::busy);
	VHAL_CHECK_EQ(rmt.transmitCount, 1U);

	rmt.Finish();
	VHAL_CHECK(!transport.IsBusy());
	VHAL_CHECK_EQ(transport.Send(std::span<const uint8>(frame)), ResultStatus::ok);
	VHAL_CHECK_EQ(rmt.transmitCount, 2U);
}


}


int main() {
	TestRmtTransport();
	return VhalCheck::Finish("TestRmt");
}
