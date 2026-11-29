#include <VHAL.h>
#include "SimAssert.h"
#include <Drivers/Interface/USB/USBProtocol.h>
#include <array>
#include <cstddef>


// The SETUP packet against the layout of USB 2.0 table 9-2 (format of setup data): bmRequestType, bRequest, then wValue, wIndex and
// wLength, each a 16-bit little-endian field. The bytes below are written by hand from that table.


namespace {


// GET_LINE_CODING to interface 1 with wLength 7: device to host (bit 7), class (bits 6..5 = 1), interface (bits 4..0 = 1).
void TestDecodeClassRequest() {
	USBSetupBytes wire{ { 0xA1, 0x21, 0x00, 0x00, 0x01, 0x00, 0x07, 0x00 } };
	USBSetupPacket packet = USBSetupPacket::Parse(wire);
	SIM_EXPECT(packet.direction == USBDirection::In);
	SIM_EXPECT(packet.type == USBRequestType::Class);
	SIM_EXPECT(packet.recipient == USBRecipient::Interface);
	SIM_EXPECT_EQ(packet.request, 0x21);
	SIM_EXPECT_EQ(packet.value, 0x0000);
	SIM_EXPECT_EQ(packet.index, 0x0001);
	SIM_EXPECT_EQ(packet.length, 0x0007);
}


// Fields whose two bytes differ, so a swapped byte order shows: wValue 0x1234, wIndex 0xABCD, wLength 0xFFFF.
void TestDecodeByteOrder() {
	USBSetupBytes wire{ { 0x00, 0x05, 0x34, 0x12, 0xCD, 0xAB, 0xFF, 0xFF } };
	USBSetupPacket packet = USBSetupPacket::Parse(wire);
	SIM_EXPECT(packet.direction == USBDirection::Out);
	SIM_EXPECT(packet.type == USBRequestType::Standard);
	SIM_EXPECT(packet.recipient == USBRecipient::Device);
	SIM_EXPECT_EQ(packet.request, 0x05);
	SIM_EXPECT_EQ(packet.value, 0x1234);
	SIM_EXPECT_EQ(packet.index, 0xABCD);
	SIM_EXPECT_EQ(packet.length, 0xFFFF);
}


// Encoding writes the same eight bytes back, and a packet of the fields above gives the wire bytes.
void TestEncodeMatchesWire() {
	constexpr std::array<uint8, USBSetupBytes::Size> wire = { 0x00, 0x05, 0x34, 0x12, 0xCD, 0xAB, 0xFF, 0xFF };
	USBSetupPacket packet = USBSetupPacket::Parse(USBSetupBytes{ { 0x00, 0x05, 0x34, 0x12, 0xCD, 0xAB, 0xFF, 0xFF } });
	USBSetupBytes encoded = packet.ToBytes();
	for (std::size_t index = 0; index < USBSetupBytes::Size; index++) {
		SIM_EXPECT_EQ(encoded.bytes[index], wire[index]);
	}

	USBSetupPacket built;
	built.direction = USBDirection::In;
	built.type = USBRequestType::Class;
	built.recipient = USBRecipient::Interface;
	built.request = 0x21;
	built.value = 0x0000;
	built.index = 0x0001;
	built.length = 0x0007;
	constexpr std::array<uint8, USBSetupBytes::Size> getLineCoding = { 0xA1, 0x21, 0x00, 0x00, 0x01, 0x00, 0x07, 0x00 };
	USBSetupBytes builtBytes = built.ToBytes();
	for (std::size_t index = 0; index < USBSetupBytes::Size; index++) {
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
