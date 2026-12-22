#include <VhalCheck.h>
#include <Protocols/Network/TcpIp/TcpSequence.h>
#include <Utilities/DataTypes.h>


// The comparisons of TCP sequence numbers modulo 2^32 (RFC 9293 section 3.4). Every pair here is at most 2^31 - 1 apart, the range in
// which the modular order is defined: the pairs across 2^32 - 1 and 0 are the ones that a plain comparison gets wrong.
using TcpIp::TcpSequence::AtOrBefore;
using TcpIp::TcpSequence::Before;
using TcpIp::TcpSequence::Later;


// Before is strict and holds across the wrap: 0xFFFFFFF0 comes before 0x10, which is 0x20 further on, and 0x10 does not come before it.
static void BeforeHoldsAcrossTheWrap() {
	VHAL_CHECK(Before(0xFFFFFFF0U, 0x00000010U));
	VHAL_CHECK(!Before(0x00000010U, 0xFFFFFFF0U));
	VHAL_CHECK(Before(0xFFFFFFFFU, 0x00000000U));
	VHAL_CHECK(!Before(0x00000000U, 0xFFFFFFFFU));
}


// Before is false for equal numbers: a number is not before itself, at the start, the middle or the end of the space.
static void BeforeIsFalseForEqualNumbers() {
	VHAL_CHECK(!Before(0U, 0U));
	VHAL_CHECK(!Before(0x80000000U, 0x80000000U));
	VHAL_CHECK(!Before(0xFFFFFFFFU, 0xFFFFFFFFU));
}


// Before of ordinary numbers, the smaller one first, one step apart and at the largest distance that is still ordered.
static void BeforeOrdersOrdinaryNumbers() {
	VHAL_CHECK(Before(1000U, 1001U));
	VHAL_CHECK(!Before(1001U, 1000U));
	VHAL_CHECK(Before(0U, 0x7FFFFFFFU));
	VHAL_CHECK(!Before(0x7FFFFFFFU, 0U));
	VHAL_CHECK(Before(0x80000001U, 0U));
}


// AtOrBefore is Before or equal, so it is true for equal numbers and across the wrap, and false for the later one of a pair.
static void AtOrBeforeAddsEquality() {
	VHAL_CHECK(AtOrBefore(0U, 0U));
	VHAL_CHECK(AtOrBefore(0xFFFFFFF0U, 0x00000010U));
	VHAL_CHECK(AtOrBefore(0xFFFFFFF0U, 0xFFFFFFF0U));
	VHAL_CHECK(!AtOrBefore(0x00000010U, 0xFFFFFFF0U));
}


// Later returns the number that comes after the other one, with the wrap counted: 0x10 is later than 0xFFFFFFF0, and the first argument is
// returned when it is the later one.
static void LaterReturnsTheLaterNumber() {
	VHAL_CHECK_EQ(Later(0xFFFFFFF0U, 0x00000010U), 0x00000010U);
	VHAL_CHECK_EQ(Later(0x00000010U, 0xFFFFFFF0U), 0x00000010U);
	VHAL_CHECK_EQ(Later(5U, 9U), 9U);
	VHAL_CHECK_EQ(Later(9U, 5U), 9U);
	VHAL_CHECK_EQ(Later(7U, 7U), 7U);
}


// The comparisons are constant expressions, so a caller can use them in a static_assert.
static_assert(Before(0xFFFFFFFFU, 0U));
static_assert(AtOrBefore(3U, 3U));
static_assert(Later(0xFFFFFFFFU, 1U) == 1U);


int main() {
	BeforeHoldsAcrossTheWrap();
	BeforeIsFalseForEqualNumbers();
	BeforeOrdersOrdinaryNumbers();
	AtOrBeforeAddsEquality();
	LaterReturnsTheLaterNumber();
	return VhalCheck::Finish("TestTcpSequence");
}
