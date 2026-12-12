#pragma once
// The MQTT data representations: the two-byte and four-byte integers, the Variable Byte Integer, UTF-8 encoded strings and binary
// data. Writer puts them into a packet buffer and Reader takes them out of a complete packet, both without allocating. Each
// Writer method writes all of its bytes or none of them, and each Reader method moves past its bytes only when it succeeds.
// RemainingLengthDecoder reads a Variable Byte Integer one byte at a time, for bytes that arrive from a stream. IsValidString
// checks a string against the rules that MQTT states as MUST. The 3.1.1 and 5.0 forms of these primitives are the same, except
// for the Four Byte Integer, which only 5.0 uses, and the minimum-length rule of the Variable Byte Integer, which only 5.0 states.
#include <Utilities/DataTypes.h>
#include <Utilities/Encoding/Utf8/Utf8.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>
#include <string_view>


namespace Mqtt {


// The largest Variable Byte Integer: four bytes of seven bits each (MQTT 5.0 section 1.5.5, MQTT 3.1.1 section 2.2.3).
inline constexpr uint32 MaxVariableByteInteger = 268435455U;

// The largest UTF-8 encoded string or binary data, in bytes: the length prefix is two bytes (MQTT 3.1.1 section 1.5.3, MQTT 5.0
// section 1.5.4).
inline constexpr uint32 MaxStringBytes = 65535U;


// Checks a UTF-8 encoded string for the rules that MQTT states as MUST (MQTT 3.1.1 section 1.5.3, MQTT 5.0 section 1.5.4): the
// string is well-formed UTF-8, has no encoding of a code point from U+D800 to U+DFFF, has no U+0000, and is at most 65535 bytes.
// The code points that MQTT says SHOULD NOT appear, such as the control characters, are accepted here.
inline bool IsValidString(std::string_view text) {
	if (text.size() > MaxStringBytes) {
		return false;
	}

	for (char character : text) {
		if (character == '\0') {
			return false;
		}
	}

	return Utf8::IsValid(text);
}


// Writes MQTT data into a packet buffer, from its first byte on. A method that does not fit in the rest of the buffer writes nothing
// and returns bufferOverflow. A value or string that the spec does not allow is refused before anything is written: a string that
// fails IsValidString returns invalidData, and a length or value above its limit returns outOfRange. GetSize is the number of bytes
// written so far, and GetFreeSize is the number of bytes left, for a caller that checks a whole packet before it writes any of it.
class Writer {
private:
	std::span<uint8> output;
	std::size_t size = 0;


public:
	explicit Writer(std::span<uint8> outputBuffer) : output(outputBuffer) {
	}


	// One byte, as is.
	ResultStatus WriteByte(uint8 value) {
		if (!HasRoom(1)) {
			return ResultStatus::bufferOverflow;
		}

		PutByte(value);
		return ResultStatus::ok;
	}


	// Two bytes, most significant first (MQTT 3.1.1 section 1.5.2, MQTT 5.0 section 1.5.2).
	ResultStatus WriteTwoByteInteger(uint16 value) {
		if (!HasRoom(2)) {
			return ResultStatus::bufferOverflow;
		}

		PutTwoBytes(value);
		return ResultStatus::ok;
	}


	// Four bytes, most significant first (MQTT 5.0 section 1.5.3).
	ResultStatus WriteFourByteInteger(uint32 value) {
		if (!HasRoom(4)) {
			return ResultStatus::bufferOverflow;
		}

		PutTwoBytes(static_cast<uint16>(value >> 16U));
		PutTwoBytes(static_cast<uint16>(value & 0xFFFFU));
		return ResultStatus::ok;
	}


	// Between one and four bytes, seven bits each, least significant group first, with the top bit set on every byte but the last
	// (MQTT 5.0 section 1.5.5). The encoding is always the shortest one, which is the only one MQTT 5.0 allows. A value above
	// MaxVariableByteInteger returns outOfRange.
	ResultStatus WriteVariableByteInteger(uint32 value) {
		if (value > MaxVariableByteInteger) {
			return ResultStatus::outOfRange;
		}

		std::size_t count = GetVariableByteSize(value);
		if (!HasRoom(count)) {
			return ResultStatus::bufferOverflow;
		}

		uint32 remaining = value;
		for (std::size_t index = 0; index < count; index++) {
			uint8 encodedByte = static_cast<uint8>(remaining % 128U);
			remaining /= 128U;
			if (remaining > 0U) {
				encodedByte = static_cast<uint8>(encodedByte | 0x80U);
			}

			PutByte(encodedByte);
		}

		return ResultStatus::ok;
	}


	// Two bytes of length, then the characters (MQTT 3.1.1 section 1.5.3, MQTT 5.0 section 1.5.4). The text is checked with
	// IsValidString before anything is written.
	ResultStatus WriteString(std::string_view text) {
		if (!IsValidString(text)) {
			return ResultStatus::invalidData;
		}

		if (!HasRoom(2 + text.size())) {
			return ResultStatus::bufferOverflow;
		}

		PutTwoBytes(static_cast<uint16>(text.size()));
		for (char character : text) {
			PutByte(static_cast<uint8>(character));
		}

		return ResultStatus::ok;
	}


	// Two bytes of length, then the bytes (MQTT 5.0 section 1.5.6). A length above MaxStringBytes returns outOfRange.
	ResultStatus WriteBinary(std::span<const uint8> data) {
		if (data.size() > MaxStringBytes) {
			return ResultStatus::outOfRange;
		}

		if (!HasRoom(2 + data.size())) {
			return ResultStatus::bufferOverflow;
		}

		PutTwoBytes(static_cast<uint16>(data.size()));
		for (uint8 byte : data) {
			PutByte(byte);
		}

		return ResultStatus::ok;
	}


	// The bytes as they are, with no length in front of them.
	ResultStatus WriteBytes(std::span<const uint8> data) {
		if (!HasRoom(data.size())) {
			return ResultStatus::bufferOverflow;
		}

		for (uint8 byte : data) {
			PutByte(byte);
		}

		return ResultStatus::ok;
	}


	// The number of bytes written so far.
	std::size_t GetSize() const {
		return size;
	}


	// The number of bytes left in the buffer.
	std::size_t GetFreeSize() const {
		return output.size() - size;
	}


	// The number of bytes the Variable Byte Integer encoding of value takes: 1 for up to 127, 2 up to 16383, 3 up to 2097151,
	// otherwise 4. The caller checks the value against MaxVariableByteInteger.
	static std::size_t GetVariableByteSize(uint32 value) {
		std::size_t count = 1;
		uint32 limit = 128U;
		while (count < 4 && value >= limit) {
			count++;
			limit *= 128U;
		}

		return count;
	}


private:
	bool HasRoom(std::size_t count) const {
		return output.size() - size >= count;
	}


	// The caller checks HasRoom first.
	void PutByte(uint8 value) {
		output[size] = value;
		size++;
	}


	void PutTwoBytes(uint16 value) {
		PutByte(static_cast<uint8>(value >> 8U));
		PutByte(static_cast<uint8>(value & 0xFFU));
	}
};


// Reads a Variable Byte Integer one byte at a time (MQTT 5.0 section 1.5.5, and the Remaining Length of MQTT 3.1.1 section 2.2.3).
// Push takes the next byte: it returns true when the value is complete, false when another byte is needed, and invalidData when
// the encoding is longer than four bytes. Once Push has returned true or an error, it returns an error until Reset is called.
// GetValue is the value of the bytes pushed so far.
class RemainingLengthDecoder {
private:
	static constexpr std::size_t MaxBytes = 4;

	uint32 value = 0;
	std::size_t bytesPushed = 0;
	bool finished = false;


public:
	Result<bool> Push(uint8 byte) {
		if (finished) {
			return ResultStatus::invalidData;
		}

		value |= static_cast<uint32>(byte & 0x7FU) << (7U * bytesPushed);
		bytesPushed++;
		if ((byte & 0x80U) == 0U) {
			finished = true;
			return true;
		}

		if (bytesPushed == MaxBytes) {
			finished = true;
			return ResultStatus::invalidData;
		}

		return false;
	}


	uint32 GetValue() const {
		return value;
	}


	void Reset() {
		value = 0;
		bytesPushed = 0;
		finished = false;
	}
};


// Reads MQTT data out of one complete packet, from its first byte on. A method reads its bytes only when all of them are in the
// packet, and then it moves past them. A read that runs past the end of the packet returns outOfBounds and leaves the position as
// it was. A value the spec does not allow returns invalidData, also with the position unchanged. GetRemaining is the number of
// bytes not read yet.
class Reader {
private:
	std::span<const uint8> packet;
	std::size_t position = 0;


public:
	explicit Reader(std::span<const uint8> packetBytes) : packet(packetBytes) {
	}


	Result<uint8> ReadByte() {
		if (GetRemaining() < 1) {
			return ResultStatus::outOfBounds;
		}

		uint8 value = packet[position];
		position += 1;
		return value;
	}


	Result<uint16> ReadTwoByteInteger() {
		if (GetRemaining() < 2) {
			return ResultStatus::outOfBounds;
		}

		uint16 value = ReadTwoBytesAt(position);
		position += 2;
		return value;
	}


	Result<uint32> ReadFourByteInteger() {
		if (GetRemaining() < 4) {
			return ResultStatus::outOfBounds;
		}

		uint32 high = ReadTwoBytesAt(position);
		uint32 low = ReadTwoBytesAt(position + 2);
		position += 4;
		return static_cast<uint32>((high << 16U) | low);
	}


	// Reads one to four bytes (MQTT 5.0 section 1.5.5). A fifth byte that still has the top bit set is too long and returns
	// invalidData. A packet that ends while the top bit is still set returns outOfBounds. An encoding that is longer than the value
	// needs is decoded as its value: MQTT 5.0 says that the sender must use the shortest form, but it does not say what a receiver
	// does with a longer one, so the reader accepts it.
	Result<uint32> ReadVariableByteInteger() {
		RemainingLengthDecoder decoder;
		for (std::size_t offset = 0; offset < GetRemaining(); offset++) {
			Result<bool> pushed = decoder.Push(packet[position + offset]);
			if (pushed.IsErr()) {
				return pushed.Error();
			}

			if (pushed.Value()) {
				position += offset + 1;
				return decoder.GetValue();
			}
		}

		return ResultStatus::outOfBounds;
	}


	// Two bytes of length, then the characters. The text must pass IsValidString, or the read returns invalidData. The result is a
	// view into the packet, not a copy.
	Result<std::string_view> ReadString() {
		if (GetRemaining() < 2) {
			return ResultStatus::outOfBounds;
		}

		std::size_t length = ReadTwoBytesAt(position);
		if (GetRemaining() - 2 < length) {
			return ResultStatus::outOfBounds;
		}

		const char* characters = reinterpret_cast<const char*>(packet.data() + position + 2);
		std::string_view text(characters, length);
		if (!IsValidString(text)) {
			return ResultStatus::invalidData;
		}

		position += 2 + length;
		return text;
	}


	// Two bytes of length, then the bytes. The result is a view into the packet.
	Result<std::span<const uint8>> ReadBinary() {
		if (GetRemaining() < 2) {
			return ResultStatus::outOfBounds;
		}

		std::size_t length = ReadTwoBytesAt(position);
		if (GetRemaining() - 2 < length) {
			return ResultStatus::outOfBounds;
		}

		std::span<const uint8> data = packet.subspan(position + 2, length);
		position += 2 + length;
		return data;
	}


	// The next count bytes, with no length in front of them. The result is a view into the packet.
	Result<std::span<const uint8>> ReadBytes(std::size_t count) {
		if (GetRemaining() < count) {
			return ResultStatus::outOfBounds;
		}

		std::span<const uint8> data = packet.subspan(position, count);
		position += count;
		return data;
	}


	// The number of bytes not read yet.
	std::size_t GetRemaining() const {
		return packet.size() - position;
	}


private:
	// The caller checks that two bytes are in the packet.
	uint16 ReadTwoBytesAt(std::size_t offset) const {
		return static_cast<uint16>((static_cast<uint16>(packet[offset]) << 8U) | static_cast<uint16>(packet[offset + 1]));
	}
};


}
