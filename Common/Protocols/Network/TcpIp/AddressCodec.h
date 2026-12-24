#pragma once
#include <Adapter/Utilities/NetworkTypes.h>
#include <Utilities/DataTypes.h>
#include <array>
#include <cstddef>
#include <span>
#include <string_view>


namespace TcpIp {


// Reads and writes the two address types of the wire: a MAC address is six bytes in the order they are sent (IEEE 802.3), and an
// IPv4 address is four bytes, the first octet first (RFC 791 section 3.1). The span forms have no bounds check: the caller checks
// that the offset and the size fit, as every codec of this folder does before it reads or writes.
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


	// True when text is a dotted IPv4 address: four decimal numbers of at most three digits, each at most 255, with no leading zero.
	static bool ParseIpv4Literal(std::string_view text, Ipv4Address& address) {
		std::array<uint8, 4> octets{};
		std::size_t index = 0U;
		for (std::size_t part = 0U; part < 4U; part++) {
			if (part > 0U) {
				if (index >= text.size() || text[index] != '.') {
					return false;
				}

				index++;
			}

			uint32 value = 0U;
			std::size_t digits = 0U;
			while (index < text.size() && text[index] >= '0' && text[index] <= '9') {
				if (digits > 0U && value == 0U) {
					return false;
				}

				value = value * 10U + static_cast<uint32>(text[index] - '0');
				if (value > 255U) {
					return false;
				}

				digits++;
				index++;
			}

			if (digits == 0U) {
				return false;
			}

			octets[part] = static_cast<uint8>(value);
		}

		if (index != text.size()) {
			return false;
		}

		address = Ipv4Address(octets[0], octets[1], octets[2], octets[3]);
		return true;
	}
};


}
