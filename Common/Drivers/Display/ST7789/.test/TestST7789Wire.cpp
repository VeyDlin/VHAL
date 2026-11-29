#include <VHAL.h>
#include <Drivers/Display/ST7789/ST7789.h>
#include <VhalCheck.h>
#include <utility>
#include <vector>


// Host tests of the ST7789 wire bytes: the column and row address data of SetWindow, and the big-endian RGB565 pixel bytes of
// WritePixels and FillRect. The bytes are checked against the ST7789V2 datasheet command set: CASET (0x2A) and RASET (0x2B) take
// four bytes, a start and an end, each a big-endian 16-bit value, and RAMWR (0x2C) takes the pixels high byte first.
// The panel is 135 by 240 with offsets 52 and 40, in Portrait.


namespace {


// One wire byte with the state of the data/command line when it is sent (true for data).
using WireByte = std::pair<bool, uint8>;


class SimulatedPin : public AGPIO {
public:
	bool high = false;


	ResultStatus SetParameters(Parameters parameters) override {
		(void)parameters;
		return ResultStatus::ok;
	}


	void Set() override {
		high = true;
	}


	void Reset() override {
		high = false;
	}
};


class SimulatedSpi : public ASPI {
public:
	std::vector<WireByte> wire;


private:
	const SimulatedPin& dataCommand;


public:
	explicit SimulatedSpi(const SimulatedPin& dataCommandLine): dataCommand(dataCommandLine) { }


	ResultStatus WriteBytes(const uint8* data, uint32 size) override {
		for (uint32 index = 0; index < size; index++) {
			wire.push_back(WireByte(dataCommand.high, data[index]));
		}
		return ResultStatus::ok;
	}
};


ST7789::Config PanelConfig() {
	ST7789::Config config{};
	config.width = 135;
	config.height = 240;
	config.offsetX = 52;
	config.offsetY = 40;
	return config;
}


// The window 10..50 by 20..60 is written as the start and end columns 62 and 102, and the start and end rows 60 and 100.
void CheckSetWindowBytes() {
	SimulatedPin dataCommand;
	SimulatedPin reset;
	SimulatedSpi spi(dataCommand);
	ST7789 panel(spi, dataCommand, reset, PanelConfig());

	VHAL_CHECK_EQ(panel.SetWindow(10, 20, 50, 60), ResultStatus::ok);

	std::vector<WireByte> expected = {
		WireByte(false, 0x2A),
		WireByte(true, 0x00), WireByte(true, 0x3E), WireByte(true, 0x00), WireByte(true, 0x66),
		WireByte(false, 0x2B),
		WireByte(true, 0x00), WireByte(true, 0x3C), WireByte(true, 0x00), WireByte(true, 0x64),
		WireByte(false, 0x2C)
	};
	VHAL_CHECK(spi.wire == expected);
}


// Row addresses above 255 take both bytes: the window 10..20 by 200..239 has the columns 62 and 72, and the rows 240 and 279.
void CheckWideAddresses() {
	SimulatedPin dataCommand;
	SimulatedPin reset;
	SimulatedSpi spi(dataCommand);
	ST7789 panel(spi, dataCommand, reset, PanelConfig());

	VHAL_CHECK_EQ(panel.SetWindow(10, 200, 20, 239), ResultStatus::ok);

	VHAL_CHECK(spi.wire.size() == 11);
	if (spi.wire.size() == 11) {
		VHAL_CHECK(spi.wire[1] == WireByte(true, 0x00));
		VHAL_CHECK(spi.wire[2] == WireByte(true, 0x3E));
		VHAL_CHECK(spi.wire[3] == WireByte(true, 0x00));
		VHAL_CHECK(spi.wire[4] == WireByte(true, 0x48));
		VHAL_CHECK(spi.wire[6] == WireByte(true, 0x00));
		VHAL_CHECK(spi.wire[7] == WireByte(true, 0xF0));
		VHAL_CHECK(spi.wire[8] == WireByte(true, 0x01));
		VHAL_CHECK(spi.wire[9] == WireByte(true, 0x17));
	}
}


// Two pixels, 0x1234 and 0xABCD, are sent high byte first with the data line high.
void CheckWritePixelsBytes() {
	SimulatedPin dataCommand;
	SimulatedPin reset;
	SimulatedSpi spi(dataCommand);
	ST7789 panel(spi, dataCommand, reset, PanelConfig());

	const uint16 pixels[2] = { 0x1234, 0xABCD };
	VHAL_CHECK_EQ(panel.WritePixels(pixels, 2), ResultStatus::ok);

	std::vector<WireByte> expected = {
		WireByte(true, 0x12), WireByte(true, 0x34), WireByte(true, 0xAB), WireByte(true, 0xCD)
	};
	VHAL_CHECK(spi.wire == expected);
}


// A filled rectangle repeats the colour high byte first in the data that follows the window.
void CheckFillRectBytes() {
	SimulatedPin dataCommand;
	SimulatedPin reset;
	SimulatedSpi spi(dataCommand);
	ST7789 panel(spi, dataCommand, reset, PanelConfig());

	VHAL_CHECK_EQ(panel.FillRect(0, 0, 2, 1, 0xF81F), ResultStatus::ok);

	VHAL_CHECK(spi.wire.size() == 11 + 4);
	if (spi.wire.size() == 11 + 4) {
		VHAL_CHECK(spi.wire[11] == WireByte(true, 0xF8));
		VHAL_CHECK(spi.wire[12] == WireByte(true, 0x1F));
		VHAL_CHECK(spi.wire[13] == WireByte(true, 0xF8));
		VHAL_CHECK(spi.wire[14] == WireByte(true, 0x1F));
	}
}


}


int main() {
	CheckSetWindowBytes();
	CheckWideAddresses();
	CheckWritePixelsBytes();
	CheckFillRectBytes();
	return VhalCheck::Finish("TestST7789Wire");
}
