#pragma once
// The fake link of the socket port size program: the TCP link of the other programs, and in addition the SYN,ACK of the gateway. The link offers
// it when the interface sends a SYN, so that the port's wait finds the handshake done after the ARP reply. The offer is made in PeekFrame, not in
// SendFrame: the frame being handled is released after the SYN is sent, and a release clears the offered frame.
#include "SizeTcpLink.h"
#include <Protocols/Network/TcpIp/TcpSegment.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>


class SizeSocketLink : public SizeTcpLink {
private:
	bool synAckPending = false;
	uint16 pendingPort = 0U;
	uint32 pendingAcknowledgment = 0U;


public:
	// Keeps the SYN of the interface, as the base does, and marks the SYN,ACK that answers it.
	ResultStatus SendFrame(std::span<const uint8> frame) override {
		ResultStatus status = SizeTcpLink::SendFrame(frame);
		if (frame.size() >= 48U && frame[12] == 0x08U && frame[13] == 0x00U && frame[23] == 6U && frame[47] == TcpIp::TcpSegment::flagSyn) {
			synAckPending = true;
			pendingPort = LastSourcePort();
			pendingAcknowledgment = LastSequence() + 1U;
		}

		return status;
	}


	// Offers the marked SYN,ACK, with the MSS option of the gateway, and then the offered frame as the base has it.
	std::span<const uint8> PeekFrame() override {
		if (synAckPending) {
			synAckPending = false;
			TcpIp::TcpSegment synAck = SizeSegment(80U, pendingPort, 20480U, pendingAcknowledgment, static_cast<uint8>(TcpIp::TcpSegment::flagSyn | TcpIp::TcpSegment::flagAcknowledge), 4096U);
			synAck.maximumSegmentSize = 1000U;
			OfferSegment(synAck);
		}

		return SizeTcpLink::PeekFrame();
	}
};
