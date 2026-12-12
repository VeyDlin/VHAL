// The MQTT data representations of MQTT 3.1.1 section 1.5 and MQTT 5.0 section 1.5: the integer limits, the Variable Byte Integer
// table of MQTT 5.0 section 1.5.5 (every boundary, encoded and decoded), the stream decoder fed one byte at a time, the UTF-8
// string rules of MQTT 3.1.1 section 1.5.3 and MQTT 5.0 section 1.5.4, and the Writer and Reader at every buffer and packet
// length. The expected bytes are written out by hand from the spec tables, not produced by the code under test.
#include <VhalCheck.h>
#include <Protocols/Network/Mqtt/Data.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>


using Mqtt::Reader;
using Mqtt::RemainingLengthDecoder;
using Mqtt::Writer;


// One row of the Variable Byte Integer table of MQTT 5.0 section 1.5.5: a value, its length, and its bytes.
struct VariableByteCase {
	uint32 value;
	std::size_t length;
	std::array<uint8, 4> encoded;
};


static constexpr std::array<VariableByteCase, 10> VariableByteCases = {
	VariableByteCase{ 0U, 1, { 0x00, 0x00, 0x00, 0x00 } },
	VariableByteCase{ 1U, 1, { 0x01, 0x00, 0x00, 0x00 } },
	VariableByteCase{ 127U, 1, { 0x7F, 0x00, 0x00, 0x00 } },
	VariableByteCase{ 128U, 2, { 0x80, 0x01, 0x00, 0x00 } },
	VariableByteCase{ 16383U, 2, { 0xFF, 0x7F, 0x00, 0x00 } },
	VariableByteCase{ 16384U, 3, { 0x80, 0x80, 0x01, 0x00 } },
	VariableByteCase{ 2097151U, 3, { 0xFF, 0xFF, 0x7F, 0x00 } },
	VariableByteCase{ 2097152U, 4, { 0x80, 0x80, 0x80, 0x01 } },
	VariableByteCase{ 268435455U, 4, { 0xFF, 0xFF, 0xFF, 0x7F } },
	VariableByteCase{ 268435454U, 4, { 0xFE, 0xFF, 0xFF, 0x7F } }
};


// One write step of a packet for the table tests: the bytes it needs, and the call.
struct WriteOperation {
	std::size_t bytes;
	ResultStatus (*write)(Writer& writer);
};


// One read step of a packet for the table tests: the bytes it needs, and the call.
struct ReadOperation {
	std::size_t bytes;
	ResultStatus (*read)(Reader& reader);
};


// The status of a Result: ok, or the error it holds.
template<typename T>
static ResultStatus StatusOf(const Result<T>& result) {
	if (result.IsOk()) {
		return ResultStatus::ok;
	}

	return result.Error();
}


// ---------------------------------------------------------------------------------------------------------------------
// Integers

static void WritesTwoAndFourByteIntegersAtTheirLimits() {
	std::array<uint8, 4> buffer{};
	Writer zeroWriter{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(zeroWriter.WriteTwoByteInteger(0U), ResultStatus::ok);
	VHAL_CHECK(buffer[0] == 0x00 && buffer[1] == 0x00);

	Writer maximumWriter{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(maximumWriter.WriteTwoByteInteger(0xFFFFU), ResultStatus::ok);
	VHAL_CHECK(buffer[0] == 0xFF && buffer[1] == 0xFF);

	Writer fourZeroWriter{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(fourZeroWriter.WriteFourByteInteger(0U), ResultStatus::ok);
	VHAL_CHECK(buffer[0] == 0x00 && buffer[1] == 0x00 && buffer[2] == 0x00 && buffer[3] == 0x00);

	Writer fourMaximumWriter{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(fourMaximumWriter.WriteFourByteInteger(0xFFFFFFFFU), ResultStatus::ok);
	VHAL_CHECK(buffer[0] == 0xFF && buffer[1] == 0xFF && buffer[2] == 0xFF && buffer[3] == 0xFF);

	Writer fourOrderWriter{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(fourOrderWriter.WriteFourByteInteger(0x01020304U), ResultStatus::ok);
	VHAL_CHECK(buffer[0] == 0x01 && buffer[1] == 0x02 && buffer[2] == 0x03 && buffer[3] == 0x04);

	std::array<uint8, 1> single{};
	Writer byteWriter{ std::span<uint8>(single) };
	VHAL_CHECK_EQ(byteWriter.WriteByte(0xFF), ResultStatus::ok);
	VHAL_CHECK(single[0] == 0xFF);
	VHAL_CHECK_EQ(byteWriter.GetSize(), 1);
}


static void ReadsTwoAndFourByteIntegersAtTheirLimits() {
	std::vector<uint8> packet = { 0xFF, 0xFF, 0x00, 0x00, 0x01, 0x02, 0x03, 0x04, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x01 };
	Reader reader{ std::span<const uint8>(packet) };

	Result<uint16> maximum = reader.ReadTwoByteInteger();
	VHAL_CHECK(maximum.IsOk());
	VHAL_CHECK_EQ(maximum.Value(), 0xFFFF);

	Result<uint16> zero = reader.ReadTwoByteInteger();
	VHAL_CHECK(zero.IsOk());
	VHAL_CHECK_EQ(zero.Value(), 0);

	Result<uint32> order = reader.ReadFourByteInteger();
	VHAL_CHECK(order.IsOk());
	VHAL_CHECK_EQ(order.Value(), 0x01020304U);

	Result<uint32> maximumFour = reader.ReadFourByteInteger();
	VHAL_CHECK(maximumFour.IsOk());
	VHAL_CHECK_EQ(maximumFour.Value(), 0xFFFFFFFFU);

	Result<uint16> lastTwo = reader.ReadTwoByteInteger();
	VHAL_CHECK(lastTwo.IsOk());
	VHAL_CHECK_EQ(lastTwo.Value(), 1);
	VHAL_CHECK_EQ(reader.GetRemaining(), 0);
}


// ---------------------------------------------------------------------------------------------------------------------
// Variable Byte Integer

static void WritesEveryVariableByteBoundary() {
	for (const VariableByteCase& row : VariableByteCases) {
		std::array<uint8, 4> buffer{};
		Writer writer{ std::span<uint8>(buffer) };
		VHAL_CHECK_EQ(writer.WriteVariableByteInteger(row.value), ResultStatus::ok);
		VHAL_CHECK_EQ(writer.GetSize(), row.length);
		for (std::size_t index = 0; index < row.length; index++) {
			VHAL_CHECK(buffer[index] == row.encoded[index]);
		}
	}
}


static void ReadsEveryVariableByteBoundary() {
	for (const VariableByteCase& row : VariableByteCases) {
		std::vector<uint8> packet(row.encoded.begin(), row.encoded.begin() + static_cast<std::ptrdiff_t>(row.length));
		Reader reader{ std::span<const uint8>(packet) };
		Result<uint32> decoded = reader.ReadVariableByteInteger();
		VHAL_CHECK(decoded.IsOk());
		VHAL_CHECK_EQ(decoded.Value(), row.value);
		VHAL_CHECK_EQ(reader.GetRemaining(), 0);
	}
}


static void RefusesVariableByteAboveTheLargestValue() {
	std::array<uint8, 8> buffer{};
	Writer writer{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(writer.WriteVariableByteInteger(268435456U), ResultStatus::outOfRange);
	VHAL_CHECK_EQ(writer.WriteVariableByteInteger(0xFFFFFFFFU), ResultStatus::outOfRange);
	VHAL_CHECK_EQ(writer.GetSize(), 0);
}


// MQTT 5.0 section 1.5.5 requires the sender to use the fewest bytes. The reader accepts a longer encoding and returns its value,
// because the spec gives no receiver action for it and MQTT 3.1.1 has no such rule.
static void ReadsNonMinimalVariableByteIntegers() {
	std::vector<uint8> zero = { 0x80, 0x00 };
	Reader zeroReader{ std::span<const uint8>(zero) };
	Result<uint32> zeroValue = zeroReader.ReadVariableByteInteger();
	VHAL_CHECK(zeroValue.IsOk());
	VHAL_CHECK_EQ(zeroValue.Value(), 0);
	VHAL_CHECK_EQ(zeroReader.GetRemaining(), 0);

	std::vector<uint8> one = { 0x81, 0x80, 0x00 };
	Reader oneReader{ std::span<const uint8>(one) };
	Result<uint32> oneValue = oneReader.ReadVariableByteInteger();
	VHAL_CHECK(oneValue.IsOk());
	VHAL_CHECK_EQ(oneValue.Value(), 1);
	VHAL_CHECK_EQ(oneReader.GetRemaining(), 0);
}


// A fifth byte with the top bit still set is too long (MQTT 5.0 section 1.5.5: the value is at most four bytes).
static void RejectsVariableByteEncodingsLongerThanFourBytes() {
	std::vector<uint8> tooLong = { 0x80, 0x80, 0x80, 0x80, 0x00 };
	Reader reader{ std::span<const uint8>(tooLong) };
	Result<uint32> decoded = reader.ReadVariableByteInteger();
	VHAL_CHECK(decoded.IsErr());
	VHAL_CHECK_EQ(decoded.Error(), ResultStatus::invalidData);
	VHAL_CHECK_EQ(reader.GetRemaining(), 5);

	std::vector<uint8> maximumWithMore = { 0xFF, 0xFF, 0xFF, 0xFF, 0x7F };
	Reader maximumReader{ std::span<const uint8>(maximumWithMore) };
	Result<uint32> maximumDecoded = maximumReader.ReadVariableByteInteger();
	VHAL_CHECK(maximumDecoded.IsErr());
	VHAL_CHECK_EQ(maximumDecoded.Error(), ResultStatus::invalidData);
	VHAL_CHECK_EQ(maximumReader.GetRemaining(), 5);
}


static void TruncatedVariableByteIsOutOfBoundsAndDoesNotMove() {
	std::vector<uint8> oneByte = { 0x80 };
	Reader oneReader{ std::span<const uint8>(oneByte) };
	Result<uint32> one = oneReader.ReadVariableByteInteger();
	VHAL_CHECK(one.IsErr());
	VHAL_CHECK_EQ(one.Error(), ResultStatus::outOfBounds);
	VHAL_CHECK_EQ(oneReader.GetRemaining(), 1);

	std::vector<uint8> threeBytes = { 0x80, 0x80, 0x80 };
	Reader threeReader{ std::span<const uint8>(threeBytes) };
	Result<uint32> three = threeReader.ReadVariableByteInteger();
	VHAL_CHECK(three.IsErr());
	VHAL_CHECK_EQ(three.Error(), ResultStatus::outOfBounds);
	VHAL_CHECK_EQ(threeReader.GetRemaining(), 3);
}


static void DecoderTakesEveryBoundaryOneByteAtATime() {
	RemainingLengthDecoder decoder;
	for (const VariableByteCase& row : VariableByteCases) {
		decoder.Reset();
		for (std::size_t index = 0; index < row.length; index++) {
			Result<bool> pushed = decoder.Push(row.encoded[index]);
			VHAL_CHECK(pushed.IsOk());
			bool complete = index + 1 == row.length;
			VHAL_CHECK(pushed.Value() == complete);
		}

		VHAL_CHECK_EQ(decoder.GetValue(), row.value);
	}
}


static void DecoderRejectsAFifthByteAndAnyByteAfterTheValue() {
	RemainingLengthDecoder tooLong;
	for (std::size_t index = 0; index < 3; index++) {
		Result<bool> pushed = tooLong.Push(0x80);
		VHAL_CHECK(pushed.IsOk());
		VHAL_CHECK(!pushed.Value());
	}

	Result<bool> fourth = tooLong.Push(0x80);
	VHAL_CHECK(fourth.IsErr());
	VHAL_CHECK_EQ(fourth.Error(), ResultStatus::invalidData);

	tooLong.Reset();
	Result<bool> first = tooLong.Push(0x05);
	VHAL_CHECK(first.IsOk());
	VHAL_CHECK(first.Value());
	VHAL_CHECK_EQ(tooLong.GetValue(), 5U);

	Result<bool> afterValue = tooLong.Push(0x01);
	VHAL_CHECK(afterValue.IsErr());
	VHAL_CHECK_EQ(afterValue.Error(), ResultStatus::invalidData);

	tooLong.Reset();
	Result<bool> again = tooLong.Push(0x01);
	VHAL_CHECK(again.IsOk());
	VHAL_CHECK(again.Value());
	VHAL_CHECK_EQ(tooLong.GetValue(), 1U);
}


// ---------------------------------------------------------------------------------------------------------------------
// UTF-8 strings (MQTT 3.1.1 section 1.5.3, MQTT 5.0 section 1.5.4)

static void AcceptsStringsOfEveryUtf8Length() {
	VHAL_CHECK(Mqtt::IsValidString(""));
	VHAL_CHECK(Mqtt::IsValidString("a"));
	VHAL_CHECK(Mqtt::IsValidString("\xC3\xA9"));
	VHAL_CHECK(Mqtt::IsValidString("\xE2\x82\xAC"));
	VHAL_CHECK(Mqtt::IsValidString("\xF0\x9D\x84\x9E"));
}


// The first and last code point of each well-formed UTF-8 range, and the code points that MQTT says SHOULD NOT appear, which the
// check must still accept (MQTT 3.1.1 section 1.5.3 and MQTT 5.0 section 1.5.4 name them only as SHOULD NOT).
static void AcceptsTheEdgesOfEachUtf8RangeAndTheShouldNotCodePoints() {
	VHAL_CHECK(Mqtt::IsValidString("\xC2\x80"));
	VHAL_CHECK(Mqtt::IsValidString("\xDF\xBF"));
	VHAL_CHECK(Mqtt::IsValidString("\xE0\xA0\x80"));
	VHAL_CHECK(Mqtt::IsValidString("\xE0\xBF\xBF"));
	VHAL_CHECK(Mqtt::IsValidString("\xE1\x80\x80"));
	VHAL_CHECK(Mqtt::IsValidString("\xED\x9F\xBF"));
	VHAL_CHECK(Mqtt::IsValidString("\xEE\x80\x80"));
	VHAL_CHECK(Mqtt::IsValidString("\xEF\xBF\xBD"));
	VHAL_CHECK(Mqtt::IsValidString("\xF0\x90\x80\x80"));
	VHAL_CHECK(Mqtt::IsValidString("\xF4\x8F\xBF\xBF"));
	VHAL_CHECK(Mqtt::IsValidString("\xEF\xBB\xBF"));
	VHAL_CHECK(Mqtt::IsValidString("\xEF\xBF\xBF"));
	VHAL_CHECK(Mqtt::IsValidString("\xEF\xBF\xBE"));
	VHAL_CHECK(Mqtt::IsValidString("\x01"));
	VHAL_CHECK(Mqtt::IsValidString("\x1F"));
	VHAL_CHECK(Mqtt::IsValidString("\x7F"));
	VHAL_CHECK(Mqtt::IsValidString("\xC2\x9F"));
}


static void RejectsOverlongForms() {
	VHAL_CHECK(!Mqtt::IsValidString("\xC0\x80"));
	VHAL_CHECK(!Mqtt::IsValidString("\xC1\xBF"));
	VHAL_CHECK(!Mqtt::IsValidString("\xE0\x80\x80"));
	VHAL_CHECK(!Mqtt::IsValidString("\xE0\x9F\xBF"));
	VHAL_CHECK(!Mqtt::IsValidString("\xF0\x80\x80\x80"));
	VHAL_CHECK(!Mqtt::IsValidString("\xF0\x8F\xBF\xBF"));
}


static void RejectsSurrogateCodePoints() {
	VHAL_CHECK(!Mqtt::IsValidString("\xED\xA0\x80"));
	VHAL_CHECK(!Mqtt::IsValidString("\xED\xAF\xBF"));
	VHAL_CHECK(!Mqtt::IsValidString("\xED\xB0\x80"));
	VHAL_CHECK(!Mqtt::IsValidString("\xED\xBF\xBF"));
}


static void RejectsCodePointsAboveUnicode() {
	VHAL_CHECK(!Mqtt::IsValidString("\xF4\x90\x80\x80"));
	VHAL_CHECK(!Mqtt::IsValidString("\xF5\x80\x80\x80"));
	VHAL_CHECK(!Mqtt::IsValidString("\xFF"));
}


static void RejectsTheNullCharacter() {
	VHAL_CHECK(!Mqtt::IsValidString(std::string_view("\0", 1)));
	VHAL_CHECK(!Mqtt::IsValidString(std::string_view("a\0b", 3)));
	VHAL_CHECK(!Mqtt::IsValidString("\xC0\x80"));
}


static void RejectsTruncatedAndStrayBytes() {
	VHAL_CHECK(!Mqtt::IsValidString("\xC3"));
	VHAL_CHECK(!Mqtt::IsValidString("\xE2\x82"));
	VHAL_CHECK(!Mqtt::IsValidString("\xF0\x9D\x84"));
	VHAL_CHECK(!Mqtt::IsValidString("ab\xE2"));
	VHAL_CHECK(!Mqtt::IsValidString("\x80"));
	VHAL_CHECK(!Mqtt::IsValidString("\xBF"));
	VHAL_CHECK(!Mqtt::IsValidString("\xFE"));
}


// 65535 bytes is the most a string can be; 65536 is refused.
static void StringLengthLimitIs65535Bytes() {
	std::string longest(65535, 'a');
	VHAL_CHECK(Mqtt::IsValidString(longest));

	std::string tooLong(65536, 'a');
	VHAL_CHECK(!Mqtt::IsValidString(tooLong));

	// Four bytes per character: 16383 characters are 65532 bytes, so three more bytes make 65535.
	std::string fourBytes;
	for (int index = 0; index < 16383; index++) {
		fourBytes += "\xF0\x9D\x84\x9E";
	}

	VHAL_CHECK_EQ(fourBytes.size(), 65532);
	VHAL_CHECK(Mqtt::IsValidString(fourBytes + "abc"));
	VHAL_CHECK(!Mqtt::IsValidString(fourBytes + "abcd"));
}


static void WriterRefusesInvalidStringsWithoutWriting() {
	std::vector<uint8> buffer(70000, 0xEE);
	Writer writer{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(writer.WriteString("\xC3"), ResultStatus::invalidData);
	VHAL_CHECK_EQ(writer.WriteString(std::string_view("a\0", 2)), ResultStatus::invalidData);
	VHAL_CHECK_EQ(writer.WriteString(std::string(65536, 'a')), ResultStatus::invalidData);
	VHAL_CHECK_EQ(writer.GetSize(), 0);

	std::vector<uint8> big(65536, 0x01);
	VHAL_CHECK_EQ(writer.WriteBinary(std::span<const uint8>(big)), ResultStatus::outOfRange);
	VHAL_CHECK_EQ(writer.GetSize(), 0);
}


static void WritesAndReadsStringsWithTheirLengthPrefix() {
	const std::array<std::string_view, 5> samples = {
		std::string_view(""),
		std::string_view("a"),
		std::string_view("\xC3\xA9"),
		std::string_view("\xE2\x82\xAC"),
		std::string_view("\xF0\x9D\x84\x9E")
	};

	for (std::string_view sample : samples) {
		std::vector<uint8> buffer(2 + sample.size(), 0xEE);
		Writer writer{ std::span<uint8>(buffer) };
		VHAL_CHECK_EQ(writer.WriteString(sample), ResultStatus::ok);
		VHAL_CHECK_EQ(writer.GetSize(), 2 + sample.size());
		VHAL_CHECK(buffer[0] == 0x00);
		VHAL_CHECK(buffer[1] == static_cast<uint8>(sample.size()));

		Reader reader{ std::span<const uint8>(buffer) };
		Result<std::string_view> text = reader.ReadString();
		VHAL_CHECK(text.IsOk());
		VHAL_CHECK(text.Value() == sample);
		VHAL_CHECK_EQ(reader.GetRemaining(), 0);
	}
}


static void ReaderRefusesInvalidStringsWithoutMoving() {
	std::vector<uint8> truncated = { 0x00, 0x01, 0xC3 };
	Reader truncatedReader{ std::span<const uint8>(truncated) };
	Result<std::string_view> broken = truncatedReader.ReadString();
	VHAL_CHECK(broken.IsErr());
	VHAL_CHECK_EQ(broken.Error(), ResultStatus::invalidData);
	VHAL_CHECK_EQ(truncatedReader.GetRemaining(), 3);

	std::vector<uint8> withNull = { 0x00, 0x02, 'a', 0x00 };
	Reader nullReader{ std::span<const uint8>(withNull) };
	Result<std::string_view> nullText = nullReader.ReadString();
	VHAL_CHECK(nullText.IsErr());
	VHAL_CHECK_EQ(nullText.Error(), ResultStatus::invalidData);
	VHAL_CHECK_EQ(nullReader.GetRemaining(), 4);
}


static void ReaderReturnsTheStringAsAViewIntoThePacket() {
	std::vector<uint8> packet = { 0x00, 0x03, 'a', 'b', 'c', 0x09 };
	Reader reader{ std::span<const uint8>(packet) };
	Result<std::string_view> text = reader.ReadString();
	VHAL_CHECK(text.IsOk());
	VHAL_CHECK(text.Value() == "abc");
	VHAL_CHECK(text.Value().data() == reinterpret_cast<const char*>(packet.data() + 2));
	VHAL_CHECK_EQ(reader.GetRemaining(), 1);
	Result<uint8> next = reader.ReadByte();
	VHAL_CHECK(next.IsOk());
	VHAL_CHECK_EQ(next.Value(), 0x09);
}


// ---------------------------------------------------------------------------------------------------------------------
// Binary data (MQTT 5.0 section 1.5.6)

static void WritesAndReadsBinaryAndRawBytes() {
	std::array<uint8, 5> payload = { 1, 2, 3, 0, 255 };
	std::array<uint8, 9> buffer{};
	Writer writer{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(writer.WriteBinary(std::span<const uint8>(payload)), ResultStatus::ok);
	VHAL_CHECK_EQ(writer.WriteBytes(std::span<const uint8>(payload).first(2)), ResultStatus::ok);
	VHAL_CHECK_EQ(writer.GetSize(), 9);
	VHAL_CHECK(buffer[0] == 0x00 && buffer[1] == 0x05 && buffer[2] == 1 && buffer[6] == 255);

	Reader reader{ std::span<const uint8>(buffer) };
	Result<std::span<const uint8>> binary = reader.ReadBinary();
	VHAL_CHECK(binary.IsOk());
	VHAL_CHECK_EQ(binary.Value().size(), 5);
	VHAL_CHECK(binary.Value()[4] == 255);
	Result<std::span<const uint8>> raw = reader.ReadBytes(2);
	VHAL_CHECK(raw.IsOk());
	VHAL_CHECK(raw.Value()[1] == 2);
	VHAL_CHECK_EQ(reader.GetRemaining(), 0);
}


// ---------------------------------------------------------------------------------------------------------------------
// Writer and Reader at every length

static ResultStatus WriteOneByte(Writer& writer) {
	return writer.WriteByte(0x5A);
}


static ResultStatus WriteTwoBytes(Writer& writer) {
	return writer.WriteTwoByteInteger(0xBEEFU);
}


static ResultStatus WriteFourBytes(Writer& writer) {
	return writer.WriteFourByteInteger(0xDEADBEEFU);
}


static ResultStatus WriteLargestVariableByte(Writer& writer) {
	return writer.WriteVariableByteInteger(268435455U);
}


static ResultStatus WriteShortVariableByte(Writer& writer) {
	return writer.WriteVariableByteInteger(128U);
}


static ResultStatus WriteEuroAndA(Writer& writer) {
	return writer.WriteString("\xE2\x82\xAC" "a");
}


static ResultStatus WriteThreeBinaryBytes(Writer& writer) {
	static constexpr std::array<uint8, 3> payload = { 1, 2, 3 };
	return writer.WriteBinary(std::span<const uint8>(payload));
}


static ResultStatus WriteTwoRawBytes(Writer& writer) {
	static constexpr std::array<uint8, 2> payload = { 7, 8 };
	return writer.WriteBytes(std::span<const uint8>(payload));
}


static const std::array<WriteOperation, 8> WriteOperations = {
	WriteOperation{ 1, &WriteOneByte },
	WriteOperation{ 2, &WriteTwoBytes },
	WriteOperation{ 4, &WriteFourBytes },
	WriteOperation{ 4, &WriteLargestVariableByte },
	WriteOperation{ 2, &WriteShortVariableByte },
	WriteOperation{ 6, &WriteEuroAndA },
	WriteOperation{ 5, &WriteThreeBinaryBytes },
	WriteOperation{ 2, &WriteTwoRawBytes }
};


// Each operation on its own: with fewer bytes of room than it needs, it returns bufferOverflow, writes nothing and leaves the
// buffer as it was. With exactly the room it needs, it succeeds.
static void WriterRunsOutOfRoomAtEveryBufferSizeForEveryOperation() {
	for (const WriteOperation& operation : WriteOperations) {
		for (std::size_t capacity = 0; capacity < operation.bytes; capacity++) {
			std::vector<uint8> buffer(capacity, 0xEE);
			Writer writer{ std::span<uint8>(buffer) };
			VHAL_CHECK_EQ(operation.write(writer), ResultStatus::bufferOverflow);
			VHAL_CHECK_EQ(writer.GetSize(), 0);
			for (uint8 byte : buffer) {
				VHAL_CHECK(byte == 0xEE);
			}
		}

		std::vector<uint8> exact(operation.bytes, 0xEE);
		Writer exactWriter{ std::span<uint8>(exact) };
		VHAL_CHECK_EQ(operation.write(exactWriter), ResultStatus::ok);
		VHAL_CHECK_EQ(exactWriter.GetSize(), operation.bytes);
	}
}


// The same sequence in one buffer: at each capacity, the writes that fit succeed, the first one that does not returns
// bufferOverflow, and GetSize is the total of the writes before it.
static void WriterKeepsTheBytesOfTheWritesThatFitAtEveryBufferSize() {
	std::size_t total = 0;
	for (const WriteOperation& operation : WriteOperations) {
		total += operation.bytes;
	}

	for (std::size_t capacity = 0; capacity <= total; capacity++) {
		std::vector<uint8> buffer(capacity, 0xEE);
		Writer writer{ std::span<uint8>(buffer) };
		std::size_t expectedSize = 0;
		for (const WriteOperation& operation : WriteOperations) {
			ResultStatus status = operation.write(writer);
			if (expectedSize + operation.bytes <= capacity) {
				VHAL_CHECK_EQ(status, ResultStatus::ok);
				expectedSize += operation.bytes;
			} else {
				VHAL_CHECK_EQ(status, ResultStatus::bufferOverflow);
				VHAL_CHECK_EQ(writer.GetSize(), expectedSize);
				break;
			}
		}

		VHAL_CHECK_EQ(writer.GetSize(), expectedSize);
	}
}


static ResultStatus ReadOneByte(Reader& reader) {
	return StatusOf(reader.ReadByte());
}


static ResultStatus ReadTwoBytes(Reader& reader) {
	return StatusOf(reader.ReadTwoByteInteger());
}


static ResultStatus ReadFourBytes(Reader& reader) {
	return StatusOf(reader.ReadFourByteInteger());
}


static ResultStatus ReadVariableByte(Reader& reader) {
	return StatusOf(reader.ReadVariableByteInteger());
}


static ResultStatus ReadAString(Reader& reader) {
	return StatusOf(reader.ReadString());
}


static ResultStatus ReadBinaryData(Reader& reader) {
	return StatusOf(reader.ReadBinary());
}


static ResultStatus ReadTwoRawBytes(Reader& reader) {
	return StatusOf(reader.ReadBytes(2));
}


static const std::array<ReadOperation, 7> ReadOperations = {
	ReadOperation{ 1, &ReadOneByte },
	ReadOperation{ 2, &ReadTwoBytes },
	ReadOperation{ 4, &ReadFourBytes },
	ReadOperation{ 3, &ReadVariableByte },
	ReadOperation{ 4, &ReadAString },
	ReadOperation{ 5, &ReadBinaryData },
	ReadOperation{ 2, &ReadTwoRawBytes }
};


// A packet of every kind of field, read from its first byte to its last. Cut at every length, the reads that fit succeed, and
// the first read that runs short returns outOfBounds and leaves the position where it was.
static void ReaderRunsShortAtEveryPacketLength() {
	std::vector<uint8> packet = {
		0x01,
		0x12, 0x34,
		0x01, 0x02, 0x03, 0x04,
		0x80, 0x80, 0x01,
		0x00, 0x02, 'a', 'b',
		0x00, 0x03, 0x01, 0x02, 0x03,
		0x0A, 0x0B
	};

	std::size_t total = 0;
	for (const ReadOperation& operation : ReadOperations) {
		total += operation.bytes;
	}

	VHAL_CHECK_EQ(total, packet.size());

	for (std::size_t length = 0; length <= packet.size(); length++) {
		Reader reader{ std::span<const uint8>(packet.data(), length) };
		std::size_t consumed = 0;
		for (const ReadOperation& operation : ReadOperations) {
			ResultStatus status = operation.read(reader);
			if (consumed + operation.bytes <= length) {
				VHAL_CHECK_EQ(status, ResultStatus::ok);
				consumed += operation.bytes;
			} else {
				VHAL_CHECK_EQ(status, ResultStatus::outOfBounds);
				break;
			}

			VHAL_CHECK_EQ(reader.GetRemaining(), length - consumed);
		}
	}
}


static void ReaderRefusesAShortBytesReadWithoutMoving() {
	std::vector<uint8> packet = { 0x01, 0x02 };
	Reader reader{ std::span<const uint8>(packet) };
	Result<std::span<const uint8>> tooMany = reader.ReadBytes(3);
	VHAL_CHECK(tooMany.IsErr());
	VHAL_CHECK_EQ(tooMany.Error(), ResultStatus::outOfBounds);
	VHAL_CHECK_EQ(reader.GetRemaining(), 2);

	Result<uint16> shortInteger = reader.ReadTwoByteInteger();
	VHAL_CHECK(shortInteger.IsOk());
	VHAL_CHECK_EQ(shortInteger.Value(), 0x0102);
	Result<uint8> none = reader.ReadByte();
	VHAL_CHECK(none.IsErr());
	VHAL_CHECK_EQ(none.Error(), ResultStatus::outOfBounds);
}


static void WriterReportsTheFreeSpaceAsItFills() {
	std::array<uint8, 4> buffer{};
	Writer writer{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(writer.GetFreeSize(), 4);

	VHAL_CHECK_EQ(writer.WriteTwoByteInteger(0x0102U), ResultStatus::ok);
	VHAL_CHECK_EQ(writer.GetFreeSize(), 2);

	// A binary value of one byte takes three bytes with its length, which do not fit in the two left: nothing is written.
	std::array<uint8, 1> payload = { 0x07 };
	VHAL_CHECK_EQ(writer.WriteBinary(std::span<const uint8>(payload)), ResultStatus::bufferOverflow);
	VHAL_CHECK_EQ(writer.GetFreeSize(), 2);
	VHAL_CHECK_EQ(writer.GetSize(), 2);

	VHAL_CHECK_EQ(writer.WriteByte(0x09), ResultStatus::ok);
	VHAL_CHECK_EQ(writer.WriteByte(0x0A), ResultStatus::ok);
	VHAL_CHECK_EQ(writer.GetFreeSize(), 0);
	VHAL_CHECK_EQ(writer.WriteByte(0x0B), ResultStatus::bufferOverflow);
	VHAL_CHECK_EQ(writer.GetSize(), 4);
}


int main() {
	WritesTwoAndFourByteIntegersAtTheirLimits();
	ReadsTwoAndFourByteIntegersAtTheirLimits();
	WritesEveryVariableByteBoundary();
	ReadsEveryVariableByteBoundary();
	RefusesVariableByteAboveTheLargestValue();
	ReadsNonMinimalVariableByteIntegers();
	RejectsVariableByteEncodingsLongerThanFourBytes();
	TruncatedVariableByteIsOutOfBoundsAndDoesNotMove();
	DecoderTakesEveryBoundaryOneByteAtATime();
	DecoderRejectsAFifthByteAndAnyByteAfterTheValue();
	AcceptsStringsOfEveryUtf8Length();
	AcceptsTheEdgesOfEachUtf8RangeAndTheShouldNotCodePoints();
	RejectsOverlongForms();
	RejectsSurrogateCodePoints();
	RejectsCodePointsAboveUnicode();
	RejectsTheNullCharacter();
	RejectsTruncatedAndStrayBytes();
	StringLengthLimitIs65535Bytes();
	WriterRefusesInvalidStringsWithoutWriting();
	WritesAndReadsStringsWithTheirLengthPrefix();
	ReaderRefusesInvalidStringsWithoutMoving();
	ReaderReturnsTheStringAsAViewIntoThePacket();
	WritesAndReadsBinaryAndRawBytes();
	WriterRunsOutOfRoomAtEveryBufferSizeForEveryOperation();
	WriterKeepsTheBytesOfTheWritesThatFitAtEveryBufferSize();
	ReaderRunsShortAtEveryPacketLength();
	ReaderRefusesAShortBytesReadWithoutMoving();
	WriterReportsTheFreeSpaceAsItFills();
	return VhalCheck::Finish("TestData");
}
