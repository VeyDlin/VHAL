#pragma once
// The ARP packet of RFC 826 for Ethernet and IPv4: 28 bytes after the Ethernet header, in the layout of RFC 826's packet format. The
// hardware type is 1 (Ethernet), the protocol type is 0x0800 (IPv4), the hardware and protocol lengths are 6 and 4, and the operation
// is 1 for a request and 2 for a reply. Any other hardware or protocol type and any other length returns notSupported, and so does any
// other operation: those are variants that these codecs do not handle. A packet shorter than 28 bytes returns invalidData.
//
// A gratuitous ARP is a packet whose sender address equals its target address. IsGratuitous() reports it, and Decode accepts it.
// Decode reads the first 28 bytes of the payload; bytes after them, such as Ethernet padding, are ignored.
//
// The fields are values, so the packet is copied out of the frame.
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/AddressCodec.h>
#include <Utilities/Data/ByteOrderCodec.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>


namespace TcpIp {


struct ArpPacket {
	static constexpr std::size_t packetSize = 28;
	static constexpr uint16 hardwareTypeEthernet = 1;
	static constexpr uint16 protocolTypeIpv4 = 0x0800;
	static constexpr uint8 hardwareLengthEthernet = 6;
	static constexpr uint8 protocolLengthIpv4 = 4;
	static constexpr uint16 operationRequest = 1;
	static constexpr uint16 operationReply = 2;

	uint16 operation = 0U;
	MacAddress senderMacAddress;
	Ipv4Address senderAddress;
	MacAddress targetMacAddress;
	Ipv4Address targetAddress;


	// True when the sender address is the target address: the packet announces the sender's own address (RFC 826, RFC 5227).
	bool IsGratuitous() const {
		return senderAddress == targetAddress;
	}


	static Result<ArpPacket> Decode(std::span<const uint8> packet) {
		if (packet.size() < packetSize) {
			return ResultStatus::invalidData;
		}

		uint16 hardwareType = ByteOrderCodec::Get<uint16, ByteOrder::big>(packet, 0);
		uint16 protocolType = ByteOrderCodec::Get<uint16, ByteOrder::big>(packet, 2);
		uint8 hardwareLength = packet[4];
		uint8 protocolLength = packet[5];
		if (hardwareType != hardwareTypeEthernet || protocolType != protocolTypeIpv4) {
			return ResultStatus::notSupported;
		}

		if (hardwareLength != MacAddress::size || protocolLength != Ipv4Address::size) {
			return ResultStatus::notSupported;
		}

		ArpPacket result;
		result.operation = ByteOrderCodec::Get<uint16, ByteOrder::big>(packet, 6);
		if (result.operation != operationRequest && result.operation != operationReply) {
			return ResultStatus::notSupported;
		}

		result.senderMacAddress = AddressCodec::GetMacAddress(packet, 8);
		result.senderAddress = AddressCodec::GetIpv4Address(packet, 14);
		result.targetMacAddress = AddressCodec::GetMacAddress(packet, 18);
		result.targetAddress = AddressCodec::GetIpv4Address(packet, 24);
		return result;
	}


	// Writes the 28 bytes of the packet. An operation other than request or reply returns notSupported. A buffer shorter than 28 bytes
	// returns bufferOverflow and writes nothing. Returns the number of bytes written.
	Result<std::size_t> Encode(std::span<uint8> buffer) const {
		if (operation != operationRequest && operation != operationReply) {
			return ResultStatus::notSupported;
		}

		if (buffer.size() < packetSize) {
			return ResultStatus::bufferOverflow;
		}

		ByteOrderCodec::Put<uint16, ByteOrder::big>(buffer, 0, hardwareTypeEthernet);
		ByteOrderCodec::Put<uint16, ByteOrder::big>(buffer, 2, protocolTypeIpv4);
		buffer[4] = hardwareLengthEthernet;
		buffer[5] = protocolLengthIpv4;
		ByteOrderCodec::Put<uint16, ByteOrder::big>(buffer, 6, operation);
		AddressCodec::PutMacAddress(buffer, 8, senderMacAddress);
		AddressCodec::PutIpv4Address(buffer, 14, senderAddress);
		AddressCodec::PutMacAddress(buffer, 18, targetMacAddress);
		AddressCodec::PutIpv4Address(buffer, 24, targetAddress);
		return packetSize;
	}
};


}
