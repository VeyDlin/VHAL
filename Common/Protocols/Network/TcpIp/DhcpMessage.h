#pragma once
// The BOOTP and DHCP message of RFC 2131 section 2 (Figure 1), with the options of RFC 2132. The fixed part is 236 bytes, then the magic
// cookie 99.130.83.99 (RFC 2132 section 2), then the options. Decode refuses (invalidData) a message shorter than the fixed part and the
// cookie, a message with another cookie, and an options area whose option runs past the end of the message. Pad (0) is skipped, End (255)
// ends the options, and the bytes after End are ignored. An area that has no End ends at its last byte, since many servers omit it.
//
// The fields sname (64 bytes) and file (128 bytes) are not parsed. A server may move options into them with option 52 (overload), and this
// codec does not read them: the options are looked for in the options field only. A client that needs such an option does not get it, and
// the message is then treated as lacking that option. Encode writes sname, file and hops as zero.
//
// Encode writes the fixed part with EncodeHeader(), then the options with DhcpOptionWriter, which copies the option values it is given and
// nothing else. A message is built in place, in a buffer that the caller owns.
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/AddressCodec.h>
#include <Utilities/Buffer/CopyBytes.h>
#include <Utilities/Data/ByteOrderCodec.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


namespace TcpIp {


// The option codes of RFC 2132 that the DHCP client uses: section 3 for the general options, section 9 for the DHCP ones.
struct DhcpOptionCode {
	static constexpr uint8 pad = 0U;
	static constexpr uint8 subnetMask = 1U;
	static constexpr uint8 router = 3U;
	static constexpr uint8 domainNameServer = 6U;
	static constexpr uint8 requestedAddress = 50U;
	static constexpr uint8 leaseTime = 51U;
	static constexpr uint8 overload = 52U;
	static constexpr uint8 messageType = 53U;
	static constexpr uint8 serverIdentifier = 54U;
	static constexpr uint8 parameterRequestList = 55U;
	static constexpr uint8 renewalTime = 58U;
	static constexpr uint8 rebindingTime = 59U;
	static constexpr uint8 clientIdentifier = 61U;
	static constexpr uint8 end = 255U;
};


// The values of option 53, the DHCP message type (RFC 2132 section 9.6).
struct DhcpMessageType {
	static constexpr uint8 discover = 1U;
	static constexpr uint8 offer = 2U;
	static constexpr uint8 request = 3U;
	static constexpr uint8 decline = 4U;
	static constexpr uint8 acknowledge = 5U;
	static constexpr uint8 negativeAcknowledge = 6U;
	static constexpr uint8 release = 7U;
	static constexpr uint8 inform = 8U;
};


// One option of a message: its code, and its value, a view into the message.
struct DhcpOption {
	uint8 code = 0U;
	std::span<const uint8> value;
};


// The options area of a message, as a view. Decode checks the whole area before it returns a message, so the iterator reads only inside it.
class DhcpOptions {
public:
	// Walks the options in order. Pad bytes are skipped and End, or the end of the area, finishes the walk.
	class Iterator {
	private:
		std::span<const uint8> area;
		std::size_t position = 0U;


	public:
		Iterator(std::span<const uint8> given, std::size_t start) : area(given), position(Settle(given, start)) {
		}


		DhcpOption operator*() const {
			DhcpOption option;
			option.code = area[position];
			std::size_t length = area[position + 1U];
			option.value = area.subspan(position + 2U, length);
			return option;
		}


		Iterator& operator++() {
			std::size_t length = area[position + 1U];
			position = Settle(area, position + 2U + length);
			return *this;
		}


		bool operator!=(const Iterator& other) const {
			return position != other.position;
		}


	private:
		// The position of the next option at or after start: Pad bytes are skipped, and End or the end of the area gives the area's size.
		static std::size_t Settle(std::span<const uint8> area, std::size_t start) {
			std::size_t position = start;
			while (position < area.size()) {
				uint8 code = area[position];
				if (code == DhcpOptionCode::end) {
					return area.size();
				}

				if (code != DhcpOptionCode::pad) {
					return position;
				}

				position++;
			}

			return area.size();
		}
	};


private:
	std::span<const uint8> area;


public:
	DhcpOptions() = default;


	// The view of an area that Validate has accepted. Decode gives one of these, so a caller never builds one from an unchecked area.
	explicit DhcpOptions(std::span<const uint8> validatedArea) : area(validatedArea) {
	}


	// Checks the area: every option has its length byte, and its value lies inside the area. Pad bytes take one byte each. Returns invalidData
	// when an option runs past the end of the area, and ok otherwise.
	static ResultStatus Validate(std::span<const uint8> given) {
		std::size_t position = 0U;
		while (position < given.size()) {
			uint8 code = given[position];
			if (code == DhcpOptionCode::end) {
				return ResultStatus::ok;
			}

			if (code == DhcpOptionCode::pad) {
				position++;
				continue;
			}

			if (position + 1U >= given.size()) {
				return ResultStatus::invalidData;
			}

			std::size_t length = given[position + 1U];
			if (position + 2U + length > given.size()) {
				return ResultStatus::invalidData;
			}

			position += 2U + length;
		}

		return ResultStatus::ok;
	}


	Iterator begin() const {
		return Iterator(area, 0U);
	}


	Iterator end() const {
		return Iterator(area, area.size());
	}


	// The value of the first option with code, and true when the message has one. The value is a view into the message.
	bool Find(uint8 code, std::span<const uint8>& value) const {
		for (DhcpOption option : *this) {
			if (option.code == code) {
				value = option.value;
				return true;
			}
		}

		return false;
	}
};


// The BOOTP and DHCP message: the fixed part of RFC 2131 Figure 1, and the options. The client and server addresses are in the fields the
// RFC names, and the options are a view into the message that Decode was given.
struct DhcpMessage {
	static constexpr std::size_t fixedSize = 236;
	static constexpr std::size_t optionsOffset = 240;
	static constexpr uint8 operationRequest = 1U;
	static constexpr uint8 operationReply = 2U;
	static constexpr uint8 hardwareTypeEthernet = 1U;
	static constexpr uint8 ethernetHardwareLength = 6U;
	static constexpr uint16 broadcastFlag = 0x8000U;
	static constexpr std::array<uint8, 4> magicCookie = { 99U, 130U, 83U, 99U };

	uint8 operation = 0U;
	uint32 transactionId = 0U;
	uint16 seconds = 0U;
	bool broadcast = false;
	Ipv4Address clientAddress;
	Ipv4Address yourAddress;
	Ipv4Address serverAddress;
	Ipv4Address gatewayAddress;
	MacAddress clientHardwareAddress;
	DhcpOptions options;


	// Reads the message. The refusals are those of the header comment: invalidData for a short message, a wrong cookie, or an option that runs
	// past the options area.
	static Result<DhcpMessage> Decode(std::span<const uint8> message) {
		if (message.size() < optionsOffset) {
			return ResultStatus::invalidData;
		}

		for (std::size_t index = 0U; index < magicCookie.size(); index++) {
			if (message[fixedSize + index] != magicCookie[index]) {
				return ResultStatus::invalidData;
			}
		}

		std::span<const uint8> area = message.subspan(optionsOffset);
		ResultStatus checked = DhcpOptions::Validate(area);
		if (checked != ResultStatus::ok) {
			return checked;
		}

		DhcpMessage result;
		result.operation = message[0];
		result.transactionId = ByteOrderCodec::Get<uint32, ByteOrder::big>(message, 4);
		result.seconds = ByteOrderCodec::Get<uint16, ByteOrder::big>(message, 8);
		uint16 flags = ByteOrderCodec::Get<uint16, ByteOrder::big>(message, 10);
		result.broadcast = (flags & broadcastFlag) != 0;
		result.clientAddress = AddressCodec::GetIpv4Address(message, 12);
		result.yourAddress = AddressCodec::GetIpv4Address(message, 16);
		result.serverAddress = AddressCodec::GetIpv4Address(message, 20);
		result.gatewayAddress = AddressCodec::GetIpv4Address(message, 24);
		result.clientHardwareAddress = AddressCodec::GetMacAddress(message, 28);
		result.options = DhcpOptions(area);
		return result;
	}


	// Writes the fixed part and the magic cookie, 240 bytes, at the start of buffer: the Ethernet hardware type and its length, the fields of this
	// message, and zeros for hops, sname, file and the rest of chaddr. The options follow, from optionsOffset. Returns optionsOffset. A buffer
	// shorter than that returns bufferOverflow and writes nothing.
	Result<std::size_t> EncodeHeader(std::span<uint8> buffer) const {
		if (buffer.size() < optionsOffset) {
			return ResultStatus::bufferOverflow;
		}

		for (std::size_t index = 0U; index < optionsOffset; index++) {
			buffer[index] = 0U;
		}

		buffer[0] = operation;
		buffer[1] = hardwareTypeEthernet;
		buffer[2] = ethernetHardwareLength;
		ByteOrderCodec::Put<uint32, ByteOrder::big>(buffer, 4, transactionId);
		ByteOrderCodec::Put<uint16, ByteOrder::big>(buffer, 8, seconds);
		ByteOrderCodec::Put<uint16, ByteOrder::big>(buffer, 10, broadcast ? broadcastFlag : static_cast<uint16>(0U));
		AddressCodec::PutIpv4Address(buffer, 12, clientAddress);
		AddressCodec::PutIpv4Address(buffer, 16, yourAddress);
		AddressCodec::PutIpv4Address(buffer, 20, serverAddress);
		AddressCodec::PutIpv4Address(buffer, 24, gatewayAddress);
		AddressCodec::PutMacAddress(buffer, 28, clientHardwareAddress);
		for (std::size_t index = 0U; index < magicCookie.size(); index++) {
			buffer[fixedSize + index] = magicCookie[index];
		}

		return optionsOffset;
	}
};


// Writes options into a buffer, from a start position, and ends the list with End. An option that does not fit, with the End that must follow
// it, is not written: the first failure is kept, nothing is written after it, and Finish() returns that failure. So a caller writes all its
// options, and checks the result of Finish() once. The result of Finish() is the length of the buffer's used part, counted from its start.
class DhcpOptionWriter {
private:
	static constexpr std::size_t maximumValueSize = 255U;
	std::span<uint8> buffer;
	std::size_t position = 0U;
	ResultStatus failure = ResultStatus::ok;


public:
	DhcpOptionWriter(std::span<uint8> target, std::size_t start) : buffer(target), position(start) {
	}


	void Add(uint8 code, std::span<const uint8> value) {
		if (failure != ResultStatus::ok) {
			return;
		}

		if (value.size() > maximumValueSize) {
			failure = ResultStatus::outOfRange;
			return;
		}

		// The option, and the End that Finish writes, must fit.
		if (position + 2U + value.size() + 1U > buffer.size()) {
			failure = ResultStatus::bufferOverflow;
			return;
		}

		buffer[position] = code;
		buffer[position + 1U] = static_cast<uint8>(value.size());
		if (!value.empty()) {
			CopyBytes(buffer.data() + position + 2U, value.data(), value.size());
		}

		position += 2U + value.size();
	}


	void AddByte(uint8 code, uint8 value) {
		std::array<uint8, 1> bytes = { value };
		Add(code, bytes);
	}


	void AddAddress(uint8 code, Ipv4Address value) {
		std::array<uint8, Ipv4Address::size> bytes{};
		AddressCodec::PutIpv4Address(bytes, 0U, value);
		Add(code, bytes);
	}


	void AddUint32(uint8 code, uint32 value) {
		std::array<uint8, 4> bytes{};
		ByteOrderCodec::Put<uint32, ByteOrder::big>(bytes, 0U, value);
		Add(code, bytes);
	}


	// Writes End, and returns the length of the used part of the buffer, or the first failure.
	Result<std::size_t> Finish() {
		if (failure != ResultStatus::ok) {
			return failure;
		}

		if (position + 1U > buffer.size()) {
			return ResultStatus::bufferOverflow;
		}

		buffer[position] = DhcpOptionCode::end;
		position++;
		return position;
	}
};


}
