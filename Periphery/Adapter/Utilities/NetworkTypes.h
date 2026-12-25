#pragma once
#include <System/System.h>
#include <Utilities/CompileTime/Require.h>
#include <array>
#include <cstddef>
#include <string_view>


// Fixed-size address types shared by the wireless and network adapters. They hold no heap memory, so they can be
// passed by value from an event callback.


// A MAC address: six bytes in the order they are sent. The text form is six hexadecimal pairs with a colon between them, and a literal
// of that form is checked while the program is compiled: MacAddress("02:00:00:AB:CD:F0"). The digits may be upper or lower case. A text of
// another form does not compile.
struct MacAddress {
	static constexpr uint8 size = 6;

	uint8 bytes[size] = {};

	constexpr MacAddress() noexcept = default;


	// The six bytes in the order they are sent: MacAddress{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x01 } }.
	constexpr MacAddress(const uint8 (&octets)[size]) noexcept {
		for (uint8 index = 0; index < size; index++) {
			bytes[index] = octets[index];
		}
	}


	template <std::size_t Length>
	consteval MacAddress(const char (&text)[Length]) noexcept {
		uint8 parsed[size] = {};
		Require<"Network: a MAC address is six hexadecimal pairs with a colon between them">(
			ParseText(std::string_view(text, Length - 1), parsed));
		for (uint8 index = 0; index < size; index++) {
			bytes[index] = parsed[index];
		}
	}


	constexpr bool operator==(const MacAddress& other) const noexcept {
		for (uint8 i = 0; i < size; i++) {
			if (bytes[i] != other.bytes[i]) {
				return false;
			}
		}
		return true;
	}

	constexpr bool operator!=(const MacAddress& other) const noexcept {
		return !(*this == other);
	}

	constexpr bool IsZero() const noexcept {
		for (uint8 i = 0; i < size; i++) {
			if (bytes[i] != 0) {
				return false;
			}
		}
		return true;
	}


private:
	// True when text is six pairs of hexadecimal digits, each pair followed by a colon except the last. octets is written only then.
	static constexpr bool ParseText(std::string_view text, uint8 (&octets)[size]) noexcept {
		if (text.size() != 3U * size - 1U) {
			return false;
		}

		for (uint8 index = 0; index < size; index++) {
			std::size_t position = 3U * index;
			int high = HexValue(text[position]);
			int low = HexValue(text[position + 1U]);
			if (high < 0 || low < 0) {
				return false;
			}

			if (index + 1U < size && text[position + 2U] != ':') {
				return false;
			}

			octets[index] = static_cast<uint8>(high * 16 + low);
		}

		return true;
	}


	// The value of one hexadecimal digit, or -1 when the character is not one.
	static constexpr int HexValue(char digit) noexcept {
		if (digit >= '0' && digit <= '9') {
			return digit - '0';
		}

		if (digit >= 'a' && digit <= 'f') {
			return digit - 'a' + 10;
		}

		if (digit >= 'A' && digit <= 'F') {
			return digit - 'A' + 10;
		}

		return -1;
	}
};



// bytes[0] is the first octet as written: 192.168.1.10 is { 192, 168, 1, 10 }.
// The literal form, Ipv4Address("192.168.1.10"), is checked while the program is compiled, and a text of another form does not compile.
// A text that arrives at run time is read with TryParse(), which returns the result. Both read the same text: four decimal numbers, each
// at most 255, with a dot between them, and no leading zero (so "01" is refused, and "0" is a valid octet).
struct Ipv4Address {
	static constexpr uint8 size = 4;

	uint8 bytes[size] = {};

	constexpr Ipv4Address() noexcept = default;


	// The four octets. A constant that is not between 0 and 255 does not compile; a value that is known only at run time is cut to its
	// low eight bits, so the caller passes octets it has checked.
	constexpr Ipv4Address(int first, int second, int third, int fourth) noexcept
		: bytes{ ToOctet(first), ToOctet(second), ToOctet(third), ToOctet(fourth) } { }


	template <std::size_t Length>
	consteval Ipv4Address(const char (&text)[Length]) noexcept {
		Ipv4Address parsed;
		Require<"Network: an IPv4 address is four decimal numbers with a dot between them">(
			TryParse(std::string_view(text, Length - 1), parsed));
		for (uint8 index = 0; index < size; index++) {
			bytes[index] = parsed.bytes[index];
		}
	}


	constexpr bool operator==(const Ipv4Address& other) const noexcept {
		for (uint8 i = 0; i < size; i++) {
			if (bytes[i] != other.bytes[i]) {
				return false;
			}
		}
		return true;
	}

	constexpr bool operator!=(const Ipv4Address& other) const noexcept {
		return !(*this == other);
	}

	constexpr bool IsZero() const noexcept {
		return bytes[0] == 0 && bytes[1] == 0 && bytes[2] == 0 && bytes[3] == 0;
	}


	// True when text is a dotted address, and address then holds it. address is not changed when the text is refused. Each number has
	// one to three digits, is at most 255, and has no leading zero.
	static constexpr bool TryParse(std::string_view text, Ipv4Address& address) noexcept {
		std::array<uint8, size> octets{};
		std::size_t index = 0U;
		for (std::size_t part = 0U; part < size; part++) {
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


private:
	// The octet of a constant that is out of range is refused while the program is compiled; at run time the check is not made.
	static constexpr uint8 ToOctet(int value) noexcept {
		Require<"Network: an IPv4 octet is not between 0 and 255">(value >= 0 && value <= 255);
		return static_cast<uint8>(value);
	}
};



// The address and port of a peer: the server a client connected to, the client of an accepted connection, or the sender
// of a datagram.
struct Endpoint {
	Ipv4Address address;
	uint16 port = 0;

	constexpr bool operator==(const Endpoint& other) const noexcept {
		return address == other.address && port == other.port;
	}

	constexpr bool operator!=(const Endpoint& other) const noexcept {
		return !(*this == other);
	}
};
