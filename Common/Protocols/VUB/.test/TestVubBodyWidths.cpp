#include "SimCheck.h"
#include <Protocols/VUB/Requests/Body.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


// The wire bytes of every integer width a body field can have, and of the other element kinds, written out by hand. An integer is
// little-endian on the wire, so its bytes are the bytes of its value in memory on the little-endian host.


namespace Widths {

enum class Code : uint16 {
	high = 0xABCD
};

struct Scalars {
	int8 small = 0;
	uint16 half = 0;
	int32 word = 0;
	uint64 wide = 0;
	float ratio = 0.0f;
	Code code = Code::high;
};

struct Switch {
	bool on = false;
};

struct Ramp {
	std::array<uint16, 2> steps{};
};

struct Inner {
	uint16 x = 0;
	int8 y = 0;
};

struct Outer {
	Inner inner{};
	uint8 tail = 0;
};

struct Opt {
	uint8 head = 0;
	uint16 extra = 5;
};

}


namespace VUB {

template<>
struct BodyOf<Widths::Scalars> {
	static consteval auto Layout() {
		return Fields<Widths::Scalars>()
			.Field<&Widths::Scalars::small>()
			.Field<&Widths::Scalars::half>()
			.Field<&Widths::Scalars::word>()
			.Field<&Widths::Scalars::wide>()
			.Field<&Widths::Scalars::ratio>()
			.Field<&Widths::Scalars::code>();
	}
};


template<>
struct BodyOf<Widths::Switch> {
	static consteval auto Layout() {
		return Fields<Widths::Switch>()
			.Field<&Widths::Switch::on>();
	}
};


template<>
struct BodyOf<Widths::Ramp> {
	static consteval auto Layout() {
		return Fields<Widths::Ramp>()
			.Field<&Widths::Ramp::steps>();
	}
};


template<>
struct BodyOf<Widths::Inner> {
	static consteval auto Layout() {
		return Fields<Widths::Inner>()
			.Field<&Widths::Inner::x>()
			.Field<&Widths::Inner::y>();
	}
};


template<>
struct BodyOf<Widths::Outer> {
	static consteval auto Layout() {
		return Fields<Widths::Outer>()
			.Field<&Widths::Outer::inner>()
			.Field<&Widths::Outer::tail>();
	}
};


template<>
struct BodyOf<Widths::Opt> {
	static consteval auto Layout() {
		return Fields<Widths::Opt>()
			.Field<&Widths::Opt::head>()
			.Optional<&Widths::Opt::extra>();
	}
};

}


// Encodes value and compares the bytes with the expected ones, in length and in every byte.
template<typename T, std::size_t N>
bool WidthsEncodeTo(const T& value, const std::array<uint8, N>& expected) {
	std::array<uint8, 32> bytes{};
	Result<std::size_t> written = VUB::Encode(value, std::span<uint8>(bytes));

	if (!written.IsOk() || written.Value() != N) {
		return false;
	}

	for (std::size_t index = 0; index < N; index++) {
		if (bytes[index] != expected[index]) {
			return false;
		}
	}

	return true;
}


// Decodes the bytes into value and returns the status.
template<typename T, std::size_t N>
ResultStatus WidthsDecodeFrom(const std::array<uint8, N>& bytes, T& value) {
	return VUB::Decode(std::span<const uint8>(bytes.data(), N), value);
}


// Every scalar width in one body, from int8 to uint64, a float and an enum over uint16: 1 + 2 + 4 + 8 + 4 + 2 bytes, little-endian.
void TestEveryIntegerWidthEncodesToItsBytes() {
	Widths::Scalars scalars{};
	scalars.small = -2;
	scalars.half = 0x0102;
	scalars.word = -2;
	scalars.wide = 0x0102030405060708ull;
	scalars.ratio = 1.0f;
	scalars.code = Widths::Code::high;
	const std::array<uint8, 21> expected = {
		0xFE,
		0x02, 0x01,
		0xFE, 0xFF, 0xFF, 0xFF,
		0x08, 0x07, 0x06, 0x05, 0x04, 0x03, 0x02, 0x01,
		0x00, 0x00, 0x80, 0x3F,
		0xCD, 0xAB,
	};
	SIM_EXPECT(WidthsEncodeTo(scalars, expected));
}


void TestEveryIntegerWidthDecodesFromItsBytes() {
	const std::array<uint8, 21> bytes = {
		0xFE,
		0x02, 0x01,
		0xFE, 0xFF, 0xFF, 0xFF,
		0x08, 0x07, 0x06, 0x05, 0x04, 0x03, 0x02, 0x01,
		0x00, 0x00, 0x80, 0x3F,
		0xCD, 0xAB,
	};
	Widths::Scalars scalars{};
	SIM_EXPECT(WidthsDecodeFrom(bytes, scalars) == ResultStatus::ok);
	SIM_EXPECT(scalars.small == -2);
	SIM_EXPECT(scalars.half == 0x0102);
	SIM_EXPECT(scalars.word == -2);
	SIM_EXPECT(scalars.wide == 0x0102030405060708ull);
	SIM_EXPECT(scalars.ratio == 1.0f);
	SIM_EXPECT(scalars.code == Widths::Code::high);
}


// A bool is 0 or 1 on the wire, and any other byte is invalidData.
void TestBoolAcceptsOneAndRejectsTwo() {
	Widths::Switch sw{};
	const std::array<uint8, 1> on = {0x01};
	SIM_EXPECT(WidthsDecodeFrom(on, sw) == ResultStatus::ok);
	SIM_EXPECT(sw.on);

	const std::array<uint8, 1> two = {0x02};
	Widths::Switch rejected{};
	SIM_EXPECT(WidthsDecodeFrom(two, rejected) == ResultStatus::invalidData);
}


// An array of uint16 is its elements in order, each little-endian.
void TestArrayOfUint16EncodesAndDecodes() {
	Widths::Ramp ramp{};
	ramp.steps = {0x0102, 0xFFFE};
	const std::array<uint8, 4> expected = {0x02, 0x01, 0xFE, 0xFF};
	SIM_EXPECT(WidthsEncodeTo(ramp, expected));

	Widths::Ramp back{};
	SIM_EXPECT(WidthsDecodeFrom(expected, back) == ResultStatus::ok);
	SIM_EXPECT(back.steps[0] == 0x0102);
	SIM_EXPECT(back.steps[1] == 0xFFFE);
}


// A nested body is written inline, with its own fields little-endian, followed by the field after it.
void TestNestedBodyIsInline() {
	Widths::Outer outer{};
	outer.inner.x = 0x1234;
	outer.inner.y = -1;
	outer.tail = 0x55;
	const std::array<uint8, 4> expected = {0x34, 0x12, 0xFF, 0x55};
	SIM_EXPECT(WidthsEncodeTo(outer, expected));

	Widths::Outer back{};
	SIM_EXPECT(WidthsDecodeFrom(expected, back) == ResultStatus::ok);
	SIM_EXPECT(back.inner.x == 0x1234);
	SIM_EXPECT(back.inner.y == -1);
	SIM_EXPECT(back.tail == 0x55);
}


// An Optional field is written when the value is encoded; when the bytes stop before it, it keeps its default.
void TestOptionalFieldRoundTripsAndKeepsItsDefault() {
	Widths::Opt full{};
	full.head = 0x07;
	full.extra = 0x1234;
	const std::array<uint8, 3> expected = {0x07, 0x34, 0x12};
	SIM_EXPECT(WidthsEncodeTo(full, expected));

	Widths::Opt back{};
	back.extra = 9;
	const std::array<uint8, 1> headOnly = {0x07};
	SIM_EXPECT(WidthsDecodeFrom(headOnly, back) == ResultStatus::ok);
	SIM_EXPECT(back.head == 0x07);
	SIM_EXPECT(back.extra == 5);

	Widths::Opt again{};
	SIM_EXPECT(WidthsDecodeFrom(expected, again) == ResultStatus::ok);
	SIM_EXPECT(again.extra == 0x1234);
}


int main() {
	TestEveryIntegerWidthEncodesToItsBytes();
	TestEveryIntegerWidthDecodesFromItsBytes();
	TestBoolAcceptsOneAndRejectsTwo();
	TestArrayOfUint16EncodesAndDecodes();
	TestNestedBodyIsInline();
	TestOptionalFieldRoundTripsAndKeepsItsDefault();
	return SimFinish("TestVubBodyWidths");
}
