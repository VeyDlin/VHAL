#pragma once
#include <array>
#include <cstddef>
#include <span>
#include <Adapter/Utilities/UsbTypes.h>
#include <Protocols/Usb/Descriptor/UsbDescriptorUtility.h>
#include <Protocols/Usb/UsbProtocol.h>
#include <Utilities/Data/ByteConverter.h>


// Constants and descriptor helpers of the CDC-ACM function: the Communications Device Class (class 0x02, subclass 0x02 for the
// abstract control model, the data class 0x0A) and the PSTN devices specification 1.2 for the requests and the notification. The
// core's UsbClassCode lists the class 0x02 and 0x0A is kept here, next to the other class constants.
constexpr uint8 usbCdcDataClassCode = 0x0A;
constexpr uint8 usbCdcAcmSubClass = 0x02;
constexpr uint8 usbCdcNoSubClass = 0x00;
constexpr uint8 usbCdcNoProtocol = 0x00;
constexpr uint8 usbCdcClassSpecificInterface = 0x24;
constexpr uint8 usbCdcHeaderSubtype = 0x00;
constexpr uint8 usbCdcCallManagementSubtype = 0x01;
constexpr uint8 usbCdcAcmSubtype = 0x02;
constexpr uint8 usbCdcUnionSubtype = 0x06;
// bcdCDC in the header descriptor. See UsbCdcAcmBuilder for the value the builder writes.
constexpr uint16 usbCdcSpecificationRelease = 0x0110;
// bmCapabilities of the ACM descriptor (PSTN 1.2 section 6.3.2): bit 1 is set, so the device supports Set_Line_Coding,
// Set_Control_Line_State, Get_Line_Coding and the Serial_State notification. The other bits are not supported.
constexpr uint8 usbCdcAcmCapabilities = 0x02;
// bmCapabilities of the Call Management descriptor: 0, the device does not handle call management itself.
constexpr uint8 usbCdcCallManagementCapabilities = 0x00;


// Class requests of the communication interface (PSTN 1.2 table 19). The values are the bRequest codes.
constexpr uint8 usbCdcSetLineCoding = 0x20;
constexpr uint8 usbCdcGetLineCoding = 0x21;
constexpr uint8 usbCdcSetControlLineState = 0x22;
constexpr uint8 usbCdcSendBreak = 0x23;
// The notification code of SERIAL_STATE (PSTN 1.2 table 21).
constexpr uint8 usbCdcSerialStateNotification = 0x20;
// The notification header is bmRequestType 0xA1 (device to host, class, interface), then bNotification and wValue 0.
constexpr uint8 usbCdcNotificationRequestType = 0xA1;
// wValue of SET_CONTROL_LINE_STATE: DTR is bit 0 ("terminal open"), RTS is bit 1 (PSTN 1.2 table 17).
constexpr uint16 usbCdcControlDtr = 0x0001;
constexpr uint16 usbCdcControlRts = 0x0002;
// The UART state bitmap of SERIAL_STATE (PSTN 1.2 table 31). Bits 7 to 15 are reserved.
constexpr uint16 usbCdcUartRxCarrier = 0x0001;
constexpr uint16 usbCdcUartTxCarrier = 0x0002;
constexpr uint16 usbCdcUartBreak = 0x0004;
constexpr uint16 usbCdcUartRingSignal = 0x0008;
constexpr uint16 usbCdcUartFraming = 0x0010;
constexpr uint16 usbCdcUartParity = 0x0020;
constexpr uint16 usbCdcUartOverRun = 0x0040;
// The notification length: the 8-byte request header and the 2-byte UART state bitmap.
constexpr uint16 usbCdcSerialStateSize = 10;
// The line coding block of SET_LINE_CODING and GET_LINE_CODING (PSTN 1.2 section 6.3.11): 7 bytes.
constexpr std::size_t usbCdcLineCodingSize = 7;


// The line coding of a serial port. The defaults are the ones a host expects before it sets anything: 115200 baud, one stop bit,
// no parity, 8 data bits.
struct UsbCdcLineCoding {
	uint32 dteRate = 115200;
	// bCharFormat: 0 is one stop bit, 1 one and a half, 2 two.
	uint8 stopBits = 0;
	// bParityType: 0 none, 1 odd, 2 even, 3 mark, 4 space.
	uint8 parity = 0;
	// bDataBits: 5, 6, 7, 8 or 16.
	uint8 dataBits = 8;
};


// Encodes the 7-byte line coding block: dwDTERate little-endian, then the three one-byte fields.
constexpr std::array<uint8, usbCdcLineCodingSize> UsbCdcEncodeLineCoding(const UsbCdcLineCoding& coding) {
	std::array<uint8, usbCdcLineCodingSize> bytes{};
	ByteConverter::Put<uint32, ByteOrder::little>(bytes, 0, coding.dteRate);
	bytes[4] = coding.stopBits;
	bytes[5] = coding.parity;
	bytes[6] = coding.dataBits;
	return bytes;
}


// Decodes the 7-byte line coding block that SET_LINE_CODING carries.
constexpr UsbCdcLineCoding UsbCdcDecodeLineCoding(std::span<const uint8> bytes) {
	UsbCdcLineCoding coding;
	coding.dteRate = ByteConverter::Get<uint32, ByteOrder::little>(bytes, 0);
	coding.stopBits = bytes[4];
	coding.parity = bytes[5];
	coding.dataBits = bytes[6];
	return coding;
}


// The class-specific functional descriptors (CDC 1.2 section 5.2.3). Each is written with its bLength first, then the CS_INTERFACE
// type 0x24 and its subtype. The interface numbers are the values the configuration resolved.
//
// Header: bcdCDC, the release the functional descriptors follow.
constexpr std::array<uint8, 5> MakeUsbCdcHeaderDescriptor() {
	std::array<uint8, 5> bytes{};
	bytes[0] = 5;
	bytes[1] = usbCdcClassSpecificInterface;
	bytes[2] = usbCdcHeaderSubtype;
	UsbDescriptorPut16(bytes, 3, usbCdcSpecificationRelease);
	return bytes;
}


// Call Management: bmCapabilities and the data interface that carries the calls.
constexpr std::array<uint8, 5> MakeUsbCdcCallManagementDescriptor(uint8 dataInterface) {
	std::array<uint8, 5> bytes{};
	bytes[0] = 5;
	bytes[1] = usbCdcClassSpecificInterface;
	bytes[2] = usbCdcCallManagementSubtype;
	bytes[3] = usbCdcCallManagementCapabilities;
	bytes[4] = dataInterface;
	return bytes;
}


// Abstract Control Management: bmCapabilities only.
constexpr std::array<uint8, 4> MakeUsbCdcAcmDescriptor() {
	std::array<uint8, 4> bytes{};
	bytes[0] = 4;
	bytes[1] = usbCdcClassSpecificInterface;
	bytes[2] = usbCdcAcmSubtype;
	bytes[3] = usbCdcAcmCapabilities;
	return bytes;
}


// Union with one slave: the master (the communication interface) and the data interface.
constexpr std::array<uint8, 5> MakeUsbCdcUnionDescriptor(uint8 masterInterface, uint8 slaveInterface) {
	std::array<uint8, 5> bytes{};
	bytes[0] = 5;
	bytes[1] = usbCdcClassSpecificInterface;
	bytes[2] = usbCdcUnionSubtype;
	bytes[3] = masterInterface;
	bytes[4] = slaveInterface;
	return bytes;
}


// The SERIAL_STATE notification (PSTN 1.2 section 6.3.5): the 8-byte request header with wIndex set to the communication interface
// and wLength 2, then the UART state bitmap. The host reads it on the interrupt IN endpoint.
constexpr std::array<uint8, usbCdcSerialStateSize> MakeUsbCdcSerialStateNotification(uint8 communicationInterface, uint16 uartState) {
	std::array<uint8, usbCdcSerialStateSize> bytes{};
	bytes[0] = usbCdcNotificationRequestType;
	bytes[1] = usbCdcSerialStateNotification;
	bytes[2] = 0;
	bytes[3] = 0;
	bytes[4] = communicationInterface;
	bytes[5] = 0;
	bytes[6] = 2;
	bytes[7] = 0;
	ByteConverter::Put<uint16, ByteOrder::little>(bytes, 8, uartState);
	return bytes;
}


// Constants of the CDC-NCM function (USB CDC Subclass Specification for Network Control Model Devices 1.0, with CDC 1.2 and ECM 1.2).
// The communication interface is class 0x02, subclass 0x0D, protocol 0x00. The data interface is class 0x0A with protocol 0x01, which
// is NTB framing (network transfer blocks, see NcmNtb16.h).
constexpr uint8 usbCdcNcmSubClass = 0x0D;
constexpr uint8 usbCdcNtbProtocol = 0x01;
// Functional descriptor subtypes: Ethernet Networking (ECM 1.2 section 3.2.1) and NCM (NCM 1.0 section 5.2.1).
constexpr uint8 usbCdcEthernetSubtype = 0x0F;
constexpr uint8 usbCdcNcmSubtype = 0x1A;
// The lengths of the two functional descriptors, and bcdNcmVersion 1.00.
constexpr uint8 usbCdcEthernetDescriptorLength = 13;
constexpr uint8 usbCdcNcmDescriptorLength = 6;
constexpr uint16 usbCdcNcmVersion = 0x0100;
// wMaxSegmentSize of the Ethernet descriptor: the largest frame, a 1500-byte payload with its 14-byte header.
constexpr uint16 usbCdcMaxSegmentSize = 1514;
// bmNetworkCapabilities bits (NCM 1.0 section 5.2.1). The function sets only the bits it implements.
constexpr uint8 usbCdcNcmCapPacketFilter = 0x01;
constexpr uint8 usbCdcNcmCapNetAddress = 0x02;
constexpr uint8 usbCdcNcmCapEncapsulatedCommand = 0x04;
constexpr uint8 usbCdcNcmCapMaxDatagramSize = 0x08;
constexpr uint8 usbCdcNcmCapCrcMode = 0x10;
constexpr uint8 usbCdcNcmCapNtbInputSize = 0x20;
// Class requests of the communication interface (NCM 1.0 table 6-2, ECM 1.2 table 6). The values are the bRequest codes.
constexpr uint8 usbCdcSetEthernetMulticastFilters = 0x40;
constexpr uint8 usbCdcSetEthernetPacketFilter = 0x43;
constexpr uint8 usbCdcGetEthernetStatistic = 0x44;
constexpr uint8 usbCdcGetNtbParameters = 0x80;
constexpr uint8 usbCdcGetNetAddress = 0x81;
constexpr uint8 usbCdcSetNetAddress = 0x82;
constexpr uint8 usbCdcGetNtbFormat = 0x83;
constexpr uint8 usbCdcSetNtbFormat = 0x84;
constexpr uint8 usbCdcGetNtbInputSize = 0x85;
constexpr uint8 usbCdcSetNtbInputSize = 0x86;
constexpr uint8 usbCdcGetMaxDatagramSize = 0x87;
constexpr uint8 usbCdcSetMaxDatagramSize = 0x88;
constexpr uint8 usbCdcGetCrcMode = 0x89;
constexpr uint8 usbCdcSetCrcMode = 0x8A;
// wValue of SET_NTB_FORMAT: 0 is NTB-16, 1 is NTB-32.
constexpr uint16 usbCdcNtbFormat16 = 0;
constexpr uint16 usbCdcNtbFormat32 = 1;
// The notification codes (NCM 1.0 table 6-3, ECM 1.2 table 4).
constexpr uint8 usbCdcNetworkConnectionNotification = 0x00;
constexpr uint8 usbCdcConnectionSpeedChangeNotification = 0x2A;
// The notification lengths: NETWORK_CONNECTION carries no data, CONNECTION_SPEED_CHANGE two 32-bit rates.
constexpr std::size_t usbCdcNetworkConnectionSize = 8;
constexpr std::size_t usbCdcConnectionSpeedChangeSize = 16;


// The Ethernet Networking functional descriptor (ECM 1.2 section 5.2.1), 13 bytes. iMACAddress is written as 0 here: the device gives
// it through a run-time string (the caller fills in the index with RawWithRuntimeString). The statistics bitmap and the power filter
// count are 0, because the function keeps neither.
constexpr std::array<uint8, usbCdcEthernetDescriptorLength> MakeUsbCdcEthernetDescriptor() {
	std::array<uint8, usbCdcEthernetDescriptorLength> bytes{};
	bytes[0] = usbCdcEthernetDescriptorLength;
	bytes[1] = usbCdcClassSpecificInterface;
	bytes[2] = usbCdcEthernetSubtype;
	UsbDescriptorPut16(bytes, 8, usbCdcMaxSegmentSize);
	return bytes;
}


// The NCM functional descriptor (NCM 1.0 section 5.2.1), 6 bytes: bcdNcmVersion and bmNetworkCapabilities.
constexpr std::array<uint8, usbCdcNcmDescriptorLength> MakeUsbCdcNcmDescriptor(uint8 capabilities) {
	std::array<uint8, usbCdcNcmDescriptorLength> bytes{};
	bytes[0] = usbCdcNcmDescriptorLength;
	bytes[1] = usbCdcClassSpecificInterface;
	bytes[2] = usbCdcNcmSubtype;
	UsbDescriptorPut16(bytes, 3, usbCdcNcmVersion);
	bytes[5] = capabilities;
	return bytes;
}


// NETWORK_CONNECTION (NCM 1.0 section 6.3.1): bmRequestType 0xA1, bNotificationCode 0, wValue 1 when connected and 0 when not, wIndex
// the communication interface, wLength 0. The packet is 8 bytes.
constexpr std::array<uint8, usbCdcNetworkConnectionSize> MakeUsbCdcNetworkConnectionNotification(uint8 communicationInterface, bool connected) {
	std::array<uint8, usbCdcNetworkConnectionSize> bytes{};
	bytes[0] = usbCdcNotificationRequestType;
	bytes[1] = usbCdcNetworkConnectionNotification;
	bytes[2] = connected ? 1 : 0;
	bytes[3] = 0;
	bytes[4] = communicationInterface;
	bytes[5] = 0;
	bytes[6] = 0;
	bytes[7] = 0;
	return bytes;
}


// CONNECTION_SPEED_CHANGE (NCM 1.0 section 6.3.2): the same header with code 0x2A, wLength 8, then DLBitRate and ULBitRate, each a
// 32-bit little-endian rate in bit/s. The packet is 16 bytes.
constexpr std::array<uint8, usbCdcConnectionSpeedChangeSize> MakeUsbCdcConnectionSpeedChangeNotification(
	uint8 communicationInterface,
	uint32 downRate,
	uint32 upRate)
{
	std::array<uint8, usbCdcConnectionSpeedChangeSize> bytes{};
	bytes[0] = usbCdcNotificationRequestType;
	bytes[1] = usbCdcConnectionSpeedChangeNotification;
	bytes[2] = 0;
	bytes[3] = 0;
	bytes[4] = communicationInterface;
	bytes[5] = 0;
	bytes[6] = 8;
	bytes[7] = 0;
	ByteConverter::Put<uint32, ByteOrder::little>(bytes, 8, downRate);
	ByteConverter::Put<uint32, ByteOrder::little>(bytes, 12, upRate);
	return bytes;
}
