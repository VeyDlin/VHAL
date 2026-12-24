#pragma once
// The congestion window of RFC 5681 and the fast recovery of RFC 6582 (NewReno). The class has no clock: the time-outs and the idle
// periods are reported by the caller, and the caller sends the segments that Window allows.
//
// The window is in bytes. The segment size is the SMSS of RFC 5681: the initial window is 4, 3 or 2 segments by its size (RFC 5681
// section 3.1), and one segment after a lost SYN. ssthresh starts arbitrarily high. Sequence numbers are compared through TcpSequence,
// so the window works across the wrap at 2^32.
//
// Each call that takes a flight size gives the bytes sent and not yet acknowledged, and each call that takes highestSent gives the
// sequence number after the last byte sent. The recover variable of RFC 6582 is the highest byte sent when a recovery was entered. Before
// the first recovery it is the byte before the initial sequence number, not the initial sequence number as RFC 6582 section 3.2 step 1 has
// it. With recover at the initial sequence number, the acknowledgment of the first data byte fails the check ack - 1 > recover, so a lost
// first segment would wait for the timer. RFC 6582 section 3.2 says that its procedures are sender-side guidance and do not affect
// interoperability, so this is a local choice.
//
// The window never exceeds 0xFFFF bytes, and Window adds at most two segments of limited transmit to it. A peer without window scaling never
// offers more than 65535 bytes, so this limit never holds a segment back. It also keeps every product of the class within 32 bits: a window
// times a segment size of 16 bits (ScaledToSegmentSize) is below 2^32, so no 64-bit division is needed.
//
// The caller tells the class what it sends: RetransmitRequested says that one segment at SND.UNA is due, and RetransmitDone is called
// when that segment is taken. Window includes the two segments of limited transmit for the first and the second duplicate (RFC 5681
// section 3.2 step 1).
#include <Protocols/Network/TcpIp/TcpSequence.h>
#include <Utilities/DataTypes.h>


namespace TcpIp {


class TcpCongestion {
private:
	// The largest window the class keeps, in bytes. The window is stopped here by CappedWindow. The window is at most 65535 bytes, a segment at
	// most 65535 bytes and the flight at most 65535 bytes, so every sum that CappedWindow receives stays below 2^32 and fits uint32.
	static constexpr uint32 maximumWindow = 0xFFFFU;

	uint32 segmentBytes = 536U;
	uint32 initialWindow = 2144U;
	uint32 congestionWindow = 2144U;
	uint32 slowStartThreshold = 0xFFFFFFFFU;
	uint32 avoidanceBytes = 0U;
	uint32 recover = 0U;
	uint32 duplicateAcknowledgments = 0U;
	bool inRecovery = false;
	bool retransmitPending = false;


public:
	// Starts the window for a connection. The initial window is one segment when the SYN was retransmitted (RFC 5681 section 3.1), and
	// otherwise the window of RFC 5681 section 3.1 for the segment size. recover is the byte before initialSequence, a departure from
	// RFC 6582 section 3.2 step 1 that the header explains: it lets a lost first data segment start a fast retransmit. The segment size is
	// at least 1.
	void Reset(uint16 segmentSize, uint32 initialSequence, bool synWasRetransmitted) {
		segmentBytes = segmentSize;
		initialWindow = CappedWindow(synWasRetransmitted ? segmentBytes : InitialWindowFor(segmentBytes));
		congestionWindow = initialWindow;
		slowStartThreshold = 0xFFFFFFFFU;
		avoidanceBytes = 0U;
		recover = initialSequence - 1U;
		duplicateAcknowledgments = 0U;
		inRecovery = false;
		retransmitPending = false;
	}


	// An ACK that moves SND.UNA by bytes. The acknowledgment is the new SND.UNA. Outside a recovery the window grows in slow start by at most
	// one segment per ACK (RFC 5681 equation 2), and in congestion avoidance by one segment for each window of bytes acknowledged (RFC 5681
	// section 3.1). In a recovery a full acknowledgment ends it (RFC 6582 section 3.2 step 3, option 1), and a partial one retransmits the
	// first unacknowledged segment and deflates the window (RFC 6582 section 3.2 step 3).
	void NewDataAcknowledged(uint32 bytes, uint32 acknowledgment, uint32 flightSize) {
		duplicateAcknowledgments = 0U;

		if (inRecovery) {
			if (TcpSequence::AtOrBefore(recover, acknowledgment - 1U)) {
				uint32 fullFlight = flightSize > segmentBytes ? flightSize : segmentBytes;
				uint32 deflated = fullFlight + segmentBytes;
				congestionWindow = CappedWindow(slowStartThreshold < deflated ? slowStartThreshold : deflated);
				inRecovery = false;
				retransmitPending = false;
				return;
			}

			congestionWindow = bytes < congestionWindow ? congestionWindow - bytes : 0U;
			if (bytes >= segmentBytes) {
				congestionWindow = CappedWindow(congestionWindow + segmentBytes);
			}

			retransmitPending = true;
			return;
		}

		if (congestionWindow < slowStartThreshold) {
			congestionWindow = CappedWindow(congestionWindow + (bytes < segmentBytes ? bytes : segmentBytes));
			return;
		}

		avoidanceBytes += bytes;
		if (avoidanceBytes >= congestionWindow) {
			avoidanceBytes -= congestionWindow;
			congestionWindow = CappedWindow(congestionWindow + segmentBytes);
		}
	}


	// A duplicate ACK (RFC 5681 section 2). Inside a recovery each one inflates the window by a segment (RFC 5681 section 3.2 step 4).
	// Outside it, the third one starts the recovery when its acknowledgment covers more than recover (RFC 6582 section 3.2 step 2):
	// ssthresh becomes max(FlightSize / 2, 2 * SMSS), the window ssthresh + 3 * SMSS, recover the highest byte sent, avoidanceBytes zero
	// so that the bytes counted before the loss do not grow the window after it, and a segment is due at SND.UNA. Returns true for that
	// third one; the other duplicates, and a third one that does not cover recover, return false and start nothing. The flight of the
	// third one is taken as the smaller of flightSize and cwnd: the segments of limited transmit lie above cwnd, and RFC 5681 section 3.2
	// step 2 keeps them out of ssthresh.
	bool DuplicateAcknowledgment(uint32 acknowledgment, uint32 flightSize, uint32 highestSent) {
		if (inRecovery) {
			congestionWindow = CappedWindow(congestionWindow + segmentBytes);
			return false;
		}

		duplicateAcknowledgments++;
		if (duplicateAcknowledgments != 3U || !TcpSequence::Before(recover, acknowledgment - 1U)) {
			return false;
		}

		uint32 flightBeforeLimitedTransmit = flightSize < congestionWindow ? flightSize : congestionWindow;
		slowStartThreshold = HalfFlight(flightBeforeLimitedTransmit);
		congestionWindow = CappedWindow(slowStartThreshold + 3U * segmentBytes);
		recover = highestSent - 1U;
		avoidanceBytes = 0U;
		inRecovery = true;
		retransmitPending = true;
		return true;
	}


	// A retransmission timer expired. The window becomes one segment (RFC 5681 section 3.1, the loss window). ssthresh is set from the flight
	// only when the segment was not already resent by the timer (RFC 5681 section 3.1, equation 4). recover becomes the highest byte sent, and
	// any recovery ends (RFC 6582 section 3.2 step 4).
	void Timeout(uint32 flightSize, uint32 highestSent, bool firstOfSegment) {
		if (firstOfSegment) {
			slowStartThreshold = HalfFlight(flightSize);
		}

		congestionWindow = segmentBytes;
		avoidanceBytes = 0U;
		recover = highestSent - 1U;
		duplicateAcknowledgments = 0U;
		inRecovery = false;
		retransmitPending = false;
	}


	// The connection was idle for more than one time-out. The window is cut to the restart window min(IW, cwnd) (RFC 5681 section 4.1).
	void Idle() {
		if (initialWindow < congestionWindow) {
			congestionWindow = initialWindow;
		}
	}


	// True when Idle() would change the window: the window is above the restart window. The interface asks it for the idle deadline, which
	// is due only when the restart changes something.
	bool AboveRestartWindow() const {
		return initialWindow < congestionWindow;
	}


	// The segment size changed. The window and the initial window are scaled by the ratio of the new size to the old one, as RFC 5681
	// section 3.1 recommends for a smaller path MTU. The segment size is at least 1.
	void SegmentSizeChanged(uint16 segmentSize) {
		congestionWindow = ScaledToSegmentSize(congestionWindow, segmentSize);
		initialWindow = ScaledToSegmentSize(initialWindow, segmentSize);
		segmentBytes = segmentSize;
	}


	// True when one segment at SND.UNA is due: after the third duplicate that started a recovery, and after a partial acknowledgment.
	bool RetransmitRequested() const {
		return retransmitPending;
	}


	// Called when the segment that RetransmitRequested asked for has been sent.
	void RetransmitDone() {
		retransmitPending = false;
	}


	// The number of bytes that may be in flight: cwnd, plus the limited transmit of the first and second duplicates outside a recovery
	// (RFC 5681 section 3.2 step 1).
	uint32 Window() const {
		if (!inRecovery && duplicateAcknowledgments > 0U && duplicateAcknowledgments < 3U) {
			return congestionWindow + duplicateAcknowledgments * segmentBytes;
		}

		return congestionWindow;
	}


private:
	// The initial window of RFC 5681 section 3.1: at most 4 segments for an SMSS of 1095 bytes or less, 3 for up to 2190 bytes, and 2 above.
	static uint32 InitialWindowFor(uint32 size) {
		if (size > 2190U) {
			return 2U * size;
		}

		if (size > 1095U) {
			return 3U * size;
		}

		return 4U * size;
	}


	// max(FlightSize / 2, 2 * SMSS), the ssthresh of RFC 5681 equation 4.
	uint32 HalfFlight(uint32 flightSize) const {
		uint32 half = flightSize / 2U;
		uint32 minimum = 2U * segmentBytes;
		return half > minimum ? half : minimum;
	}


	// The window of bytes, stopped at maximumWindow. Every place that grows the window passes its new value through here.
	static uint32 CappedWindow(uint32 bytes) {
		return bytes < maximumWindow ? bytes : maximumWindow;
	}


	// The window scaled to a new segment size. value is at most maximumWindow and the segment size at most 65535, so the product is below 2^32 and
	// the division is in 32 bits. The result is at most maximumWindow, since its size is at most the one that was scaled.
	uint32 ScaledToSegmentSize(uint32 value, uint16 segmentSize) const {
		uint32 scaled = value * segmentSize / segmentBytes;
		return scaled < maximumWindow ? scaled : maximumWindow;
	}
};


}
