#include <VHAL.h>
#include "SimAssert.h"
#include <Protocols/Usb/UsbProtocol.h>
#include <array>
#include <cstddef>


// The SETUP packet against the layout of USB 2.0 table 9-2 (format of setup data): bmRequestType, bRequest, then wValue, wIndex and
// wLength, each a 16-bit little-endian field. The bytes below are written by hand from that table.


namespace {


// GET_LINE_CODING to interface 1 with wLength 7: device to host (bit 7), class (bits 6..5 = 1), interface (bits 4..0 = 1).
void TestDecodeClassRequest() {
	UsbSetupBytes wire{ { 0xA1, 0x21, 0x00, 0x00, 0x01, 0x00, 0x07, 0x00 } };
	UsbSetupPacket packet = UsbSetupPacket::Parse(wire);
	SIM_EXPECT(packet.direction == UsbDirection::In);
	SIM_EXPECT(packet.type == UsbRequestType::Class);
	SIM_EXPECT(packet.recipient == UsbRecipient::Interface);
	SIM_EXPECT_EQ(packet.request, 0x21);
	SIM_EXPECT_EQ(packet.value, 0x0000);
	SIM_EXPECT_EQ(packet.index, 0x0001);
	SIM_EXPECT_EQ(packet.length, 0x0007);
}


// Fields whose two bytes differ, so a swapped byte order shows: wValue 0x1234, wIndex 0xABCD, wLength 0xFFFF.
void TestDecodeByteOrder() {
	UsbSetupBytes wire{ { 0x00, 0x05, 0x34, 0x12, 0xCD, 0xAB, 0xFF, 0xFF } };
	UsbSetupPacket packet = UsbSetupPacket::Parse(wire);
	SIM_EXPECT(packet.direction == UsbDirection::Out);
	SIM_EXPECT(packet.type == UsbRequestType::Standard);
	SIM_EXPECT(packet.recipient == UsbRecipient::Device);
	SIM_EXPECT_EQ(packet.request, 0x05);
	SIM_EXPECT_EQ(packet.value, 0x1234);
	SIM_EXPECT_EQ(packet.index, 0xABCD);
	SIM_EXPECT_EQ(packet.length, 0xFFFF);
}


// Encoding writes the same eight bytes back, and a packet of the fields above gives the wire bytes.
void TestEncodeMatchesWire() {
	constexpr std::array<uint8, UsbSetupBytes::Size> wire = { 0x00, 0x05, 0x34, 0x12, 0xCD, 0xAB, 0xFF, 0xFF };
	UsbSetupPacket packet = UsbSetupPacket::Parse(UsbSetupBytes{ { 0x00, 0x05, 0x34, 0x12, 0xCD, 0xAB, 0xFF, 0xFF } });
	UsbSetupBytes encoded = packet.ToBytes();
	for (std::size_t index = 0; index < UsbSetupBytes::Size; index++) {
		SIM_EXPECT_EQ(encoded.bytes[index], wire[index]);
	}

	UsbSetupPacket built;
	built.direction = UsbDirection::In;
	built.type = UsbRequestType::Class;
	built.recipient = UsbRecipient::Interface;
	built.request = 0x21;
	built.value = 0x0000;
	built.index = 0x0001;
	built.length = 0x0007;
	constexpr std::array<uint8, UsbSetupBytes::Size> getLineCoding = { 0xA1, 0x21, 0x00, 0x00, 0x01, 0x00, 0x07, 0x00 };
	UsbSetupBytes builtBytes = built.ToBytes();
	for (std::size_t index = 0; index < UsbSetupBytes::Size; index++) {
		SIM_EXPECT_EQ(builtBytes.bytes[index], getLineCoding[index]);
	}
}


}


int main() {
	TestDecodeClassRequest();
	TestDecodeByteOrder();
	TestEncodeMatchesWire();
	return SimTest::Finish("TestSetupPacketBytes");
}
