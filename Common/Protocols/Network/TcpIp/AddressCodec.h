#pragma once
#include <Adapter/Utilities/NetworkTypes.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <span>


namespace TcpIp {


// Reads and writes the two address types of the wire: a MAC address is six bytes in the order they are sent (IEEE 802.3), and an
// IPv4 address is four bytes, the first octet first (RFC 791 section 3.1). The span forms have no bounds check: the caller checks
// that the offset and the size fit, as every codec of this folder does before it reads or writes. The text form of an IPv4 address
// is read by Ipv4Address::TryParse (Adapter/Utilities/NetworkTypes.h).
struct AddressCodec {
	static MacAddress GetMacAddress(std::span<const uint8> bytes, std::size_t offset) {
		MacAddress address;
		for (uint8 index = 0; index < MacAddress::size; index++) {
			address.bytes[index] = bytes[offset + index];
		}

		return address;
	}


	static void PutMacAddress(std::span<uint8> bytes, std::size_t offset, const MacAddress& address) {
		for (uint8 index = 0; index < MacAddress::size; index++) {
			bytes[offset + index] = address.bytes[index];
		}
	}


	static Ipv4Address GetIpv4Address(std::span<const uint8> bytes, std::size_t offset) {
		return Ipv4Address(bytes[offset], bytes[offset + 1], bytes[offset + 2], bytes[offset + 3]);
	}


	static void PutIpv4Address(std::span<uint8> bytes, std::size_t offset, const Ipv4Address& address) {
		for (uint8 index = 0; index < Ipv4Address::size; index++) {
			bytes[offset + index] = address.bytes[index];
		}
	}
};


}
