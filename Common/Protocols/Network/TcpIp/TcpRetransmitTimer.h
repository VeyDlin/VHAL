#pragma once
// The retransmission timeout of RFC 6298 in whole milliseconds. The timer keeps SRTT and RTTVAR with the RFC's clock granularity G of one
// millisecond. The arithmetic is integer: SRTT is kept times 8 and RTTVAR times 4, so alpha = 1/8 and beta = 1/4 are shifts, and K = 4 is
// the scale of RTTVAR. The fractions that the integer divisions drop are below one millisecond each.
//
// The timer has no clock. The caller measures a round trip and passes it to Sample, and it passes only round trips of segments that were
// not retransmitted (RFC 6298 section 3, Karn's algorithm). A round trip is at most 2^28 - 1 milliseconds. The caller asks TimeoutMs for the
// time to wait, and it calls BackOff when the timer expires.
//
// The minimum that Reset takes is the floor of the timeout (RFC 6298 section 2.4). It is at most maximumMs. The timeout is never above
// maximumMs (RFC 6298 section 2.5).
#include <Utilities/DataTypes.h>


namespace TcpIp {


class TcpRetransmitTimer {
public:
	static constexpr uint32 initialMs = 1000U;
	static constexpr uint32 afterSynTimeoutMs = 3000U;
	static constexpr uint32 maximumMs = 60000U;


private:
	uint32 floorMs = 1000U;
	uint32 timeoutMs = 1000U;
	uint32 smoothedScaled = 0U;
	uint32 variationScaled = 0U;
	bool hasSample = false;


public:
	// Starts the timer again with the given floor. The timeout is one second, or the floor when the floor is above one second
	// (RFC 6298 section 2.1 and 2.4). The samples and the back-off are discarded.
	void Reset(uint32 minimumMs) {
		floorMs = minimumMs;
		hasSample = false;
		smoothedScaled = 0U;
		variationScaled = 0U;
		timeoutMs = Bounded(initialMs);
	}


	// Takes one round trip of a segment that was not retransmitted, in milliseconds (RFC 6298 section 2.2 for the first one and section 2.3
	// for the others). The timeout is computed again from SRTT and RTTVAR, so a sample ends a back-off.
	void Sample(uint32 roundTripMs) {
		if (!hasSample) {
			smoothedScaled = roundTripMs * 8U;
			variationScaled = roundTripMs * 2U;
			hasSample = true;
		} else {
			uint32 smoothedMs = smoothedScaled / 8U;
			uint32 difference = smoothedMs > roundTripMs ? smoothedMs - roundTripMs : roundTripMs - smoothedMs;
			variationScaled = variationScaled - variationScaled / 4U + difference;
			smoothedScaled = smoothedScaled - smoothedScaled / 8U + roundTripMs;
		}

		uint32 clockTerm = variationScaled > 1U ? variationScaled : 1U;
		timeoutMs = Bounded(smoothedScaled / 8U + clockTerm);
	}


	// Doubles the timeout after an expiry (RFC 6298 section 5.5), up to maximumMs.
	void BackOff() {
		timeoutMs = Bounded(timeoutMs * 2U);
	}


	// The timeout of a SYN that expired: when data starts after the handshake, a timeout below three seconds becomes three seconds
	// (RFC 6298 section 5.7). A larger timeout is kept.
	void HandshakeAfterTimeout() {
		if (timeoutMs < afterSynTimeoutMs) {
			timeoutMs = afterSynTimeoutMs;
		}
	}


	// The time to wait before the next retransmission, in milliseconds.
	uint32 TimeoutMs() const {
		return timeoutMs;
	}


private:
	uint32 Bounded(uint32 value) const {
		if (value < floorMs) {
			return floorMs;
		}

		if (value > maximumMs) {
			return maximumMs;
		}

		return value;
	}
};


}
