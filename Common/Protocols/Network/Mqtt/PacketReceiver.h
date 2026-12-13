#pragma once
// The receiving side of an MQTT byte stream, shared by the client and the broker (MQTT 3.1.1 section 2.2, MQTT 5.0 section 2.1). Each
// connection owns one PacketReceiver with a buffer of BufferSize bytes. Receive reads bytes from a Connection into that buffer and
// hands out one complete packet at a time. Nothing is allocated, and a packet that does not fit in the buffer is refused, so the
// largest packet that the receiver accepts is set by BufferSize.
//
// Receive reads from the connection at most once per call, into the free part of the buffer, with the timeout that the caller gives.
// The caller loops on its own clock. A packet that is already in the buffer comes back without a read. The Packet that GetPacket
// returns is a view into the buffer, so it stays valid until Release. Release drops that packet, and the bytes that followed it move to
// the front of the buffer. Those bytes may be the start of the next packet, which Receive then completes with the next read.
//
// The Remaining Length is read as MQTT 3.1.1 section 2.2.3 gives it: one to four bytes, seven bits each, least significant group first,
// with the top bit set on every byte but the last. A fifth byte returns invalidData. The fixed header's type and flags are checked as
// soon as the first byte arrives, so a bad packet is refused without waiting for the rest of its bytes. FixedHeader::Decode checks the
// whole header once the Remaining Length is known.
//
// After an error the caller closes the connection and calls Reset, which drops every buffered byte. The errors are: outOfRange when the
// packet is larger than BufferSize, invalidData for a Remaining Length longer than four bytes, the errors of FixedHeader::Decode, and
// the errors of the connection, including noConnection.
#include <Protocols/Network/Mqtt/Packet.h>
#include <Protocols/Network/Mqtt/Transport.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <cstring>
#include <span>


namespace Mqtt {


// One complete packet: its fixed header, and the body, which is the Remaining Length bytes after the fixed header. A packet with no
// body (PINGREQ, PINGRESP, DISCONNECT in MQTT 3.1.1) has an empty body. The body is a view into the receiver's buffer, valid until
// Release.
struct Packet {
	FixedHeader header;
	std::span<const uint8> body;
};


// acceptVersion5 is false for the MQTT 3.1.1 receiver, which refuses a Version5 with notSupported, as before. A 5.0 client sets it, and its
// receiver reads the fixed header with FixedHeader::DecodeVersion5. The receiver is otherwise the same, so the 3.1.1 one costs nothing more.
template <std::size_t BufferSize, bool acceptVersion5 = false>
class PacketReceiver {
	static_assert(BufferSize > 0U, "PacketReceiver needs a buffer of at least one byte");

private:
	// The bytes received and not yet released. The first filled bytes of the buffer are valid, and the rest is free.
	std::array<uint8, BufferSize> buffer{};
	std::size_t filled = 0U;

	// The size of the held packet, fixed header included, as it arrived. It is kept rather than computed from the header, because a
	// Remaining Length may be encoded in more bytes than its shortest form.
	std::size_t heldSize = 0U;
	bool holding = false;
	Packet held{};


public:
	// Returns true when a complete packet is in the buffer: GetPacket gives it until Release. Returns false when the packet is not
	// complete yet, or when the connection's read timed out with nothing received. Otherwise returns the error, and the caller closes
	// the connection and calls Reset.
	//
	// When the buffer already holds a complete packet, the call returns true without a read. Otherwise it reads once, into the free part
	// of the buffer, with timeoutMs. A read that returns 0 bytes returns false. A read that reports more bytes than the free part holds
	// breaks the Connection contract, and returns outOfRange. The bytes received before that read are unchanged, and the count of
	// buffered bytes does not grow.
	//
	// A call while a packet is held and not released is a usage error. It returns busy, reads nothing, and changes nothing: the held
	// packet stays valid. The connection is not in fault, so the caller releases the packet and calls Receive again, and does not close.
	template <Connection ConnectionType>
	Result<bool> Receive(ConnectionType& connection, ProtocolVersion version, uint32 timeoutMs) {
		if (holding) {
			return ResultStatus::busy;
		}

		Result<bool> parsed = TryParse(version);
		if (parsed.IsErr() || parsed.Value()) {
			return parsed;
		}

		std::size_t freeSize = BufferSize - filled;
		std::span<uint8> freeSpace(buffer.data() + filled, freeSize);
		Result<uint32> received = connection.Read(freeSpace, timeoutMs);
		if (received.IsErr()) {
			return received.Error();
		}

		if (received.Value() == 0U) {
			return false;
		}

		if (received.Value() > freeSize) {
			return ResultStatus::outOfRange;
		}

		filled += static_cast<std::size_t>(received.Value());
		return TryParse(version);
	}


	// The packet that the last true from Receive returned. It is a view into the buffer and is valid until Release. Call it only after
	// Receive returned true: before that, and after Release, the value is empty.
	const Packet& GetPacket() const {
		return held;
	}


	// The caller is done with the held packet. Its bytes are dropped, and the bytes after it move to the front of the buffer. Without a
	// held packet, Release does nothing.
	//
	// The source and the destination overlap, since the bytes move down over the packet. CopyBytes is memcpy and is only for ranges that
	// do not overlap, so this move uses std::memmove.
	void Release() {
		if (!holding) {
			return;
		}

		std::size_t remaining = filled - heldSize;
		std::memmove(buffer.data(), buffer.data() + heldSize, remaining);
		filled = remaining;
		holding = false;
		held = Packet{};
	}


	// Drops every buffered byte and any held packet. The caller calls it for a new connection, after the old one is closed.
	void Reset() {
		filled = 0U;
		heldSize = 0U;
		holding = false;
	}


private:
	// The fixed header of the packet, by the receiver's version: the 3.1.1 rules of FixedHeader::Decode, or the 5.0 rules of DecodeVersion5 when
	// acceptVersion5 is set. The 3.1.1 branch is the only one for the 3.1.1 receiver, so its refusal of Version5 stays as it was.
	static Result<FixedHeader> ReadHeader(ProtocolVersion version, uint8 firstByte, uint32 remainingLength) {
		if constexpr (acceptVersion5) {
			return FixedHeader::DecodeVersion5(firstByte, remainingLength);
		} else {
			return FixedHeader::Decode(version, firstByte, remainingLength);
		}
	}


	// Looks at the bytes in the buffer, from the first one. Returns true, with held and heldSize set, when they start with a complete
	// packet. Returns false when the packet needs more bytes. Returns the error when the packet cannot be accepted.
	Result<bool> TryParse(ProtocolVersion version) {
		if (filled == 0U) {
			return false;
		}

		// The type and flags do not depend on the Remaining Length, so they are checked now, with a length of 0.
		Result<FixedHeader> typeAndFlags = ReadHeader(version, buffer[0], 0U);
		if (typeAndFlags.IsErr()) {
			return typeAndFlags.Error();
		}

		RemainingLengthDecoder decoder;
		std::size_t headerSize = 0U;
		for (std::size_t offset = 1U; offset < filled; offset++) {
			Result<bool> pushed = decoder.Push(buffer[offset]);
			if (pushed.IsErr()) {
				return pushed.Error();
			}

			if (pushed.Value()) {
				headerSize = offset + 1U;
				break;
			}
		}

		if (headerSize == 0U) {
			// The Remaining Length is still incomplete. A full buffer cannot take the rest of the packet, so the packet is too large.
			if (filled == BufferSize) {
				return ResultStatus::outOfRange;
			}

			return false;
		}

		uint32 remainingLength = decoder.GetValue();
		Result<FixedHeader> header = ReadHeader(version, buffer[0], remainingLength);
		if (header.IsErr()) {
			return header.Error();
		}

		std::size_t packetSize = headerSize + static_cast<std::size_t>(remainingLength);
		if (packetSize > BufferSize) {
			return ResultStatus::outOfRange;
		}

		if (packetSize > filled) {
			return false;
		}

		held.header = header.Value();
		held.body = std::span<const uint8>(buffer.data() + headerSize, static_cast<std::size_t>(remainingLength));
		heldSize = packetSize;
		holding = true;
		return true;
	}
};


}
