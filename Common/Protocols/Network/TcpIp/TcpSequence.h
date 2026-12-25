#pragma once
// The comparisons of TCP sequence numbers. A sequence number is an unsigned 32-bit value, and the sequence space wraps from 2^32 - 1 to 0,
// so every comparison is made modulo 2^32 (RFC 9293 section 3.4): a number comes before another one when the difference of the two,
// read as a signed 32-bit value, is negative. The comparisons are valid for numbers less than 2^31 apart. A pair exactly 2^31 apart has
// no order: Before returns true for both orders, so the callers keep the numbers they compare within 2^31 - 1 of each other.
//
// Code that holds sequence numbers compares them only through these functions, never with a plain < or >.
#include <Utilities/DataTypes.h>


namespace TcpIp {


namespace TcpSequence {


// True when a comes before b in the sequence space. Equal numbers are not before each other.
constexpr bool Before(uint32 a, uint32 b) {
	return static_cast<int32>(a - b) < 0;
}


// True when a comes before b or is equal to it.
constexpr bool AtOrBefore(uint32 a, uint32 b) {
	return a == b || Before(a, b);
}


// The one of the two numbers that comes later. Equal numbers give the same value either way.
constexpr uint32 Later(uint32 a, uint32 b) {
	return Before(a, b) ? b : a;
}


// The sequence check of RFC 9293 section 3.10.7.4, first step, with the four cases of its table 6. receiveNext is RCV.NXT and window is RCV.WND.
// With a zero window the special allowance of the same section takes a segment at RCV.NXT, so that its ACK is processed; its text and FIN are then
// dropped by the connection, and an ACK is owed. The length is the SEG.LEN of the segment, which counts its SYN and its FIN. A connection and a
// TIME-WAIT entry check their segments with this one function.
constexpr bool Acceptable(uint32 receiveNext, uint32 window, uint32 sequence, uint32 length) {
	if (window == 0U) {
		return sequence == receiveNext;
	}

	uint32 windowEnd = receiveNext + window;
	if (length == 0U) {
		return AtOrBefore(receiveNext, sequence) && Before(sequence, windowEnd);
	}

	uint32 lastByte = sequence + length - 1U;
	bool startsInside = AtOrBefore(receiveNext, sequence) && Before(sequence, windowEnd);
	bool endsInside = AtOrBefore(receiveNext, lastByte) && Before(lastByte, windowEnd);
	return startsInside || endsInside;
}


}


}
