#include "TcpInterfaceTestSupport.h"
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/TcpSegment.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cstddef>
#include <span>


// A SYN that arrives in SYN-RECEIVED of a passively opened connection, with a sequence number inside the receive window and not the first one.
// RFC 9293 section 3.10.7.4, fourth step: "If the connection was initiated with a passive OPEN, then return this connection to the LISTEN state
// and return." The segment is then dropped, and nothing is sent for it. The peer's ACK of the first SYN,ACK then finds no connection and draws a
// RST, and a new SYN opens a new connection. RFC 5961 section 4 gives the challenge ACK only to the synchronized states, and SYN-RECEIVED is not
// one of them. The first check fails today: the stack answers the second SYN with a challenge ACK and keeps the half-open connection.
using namespace InterfaceTest;


inline constexpr uint16 returnListenPort = 80U;
inline constexpr uint32 returnPeerIsn = 1000U;
inline constexpr Endpoint returnPeer{ addressB, 40000U };


inline constexpr auto BuildReturnToListen() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(2U).TcpListeners(1U);
}


using ReturnToListen = TcpIp::Interface<&BuildReturnToListen>;


static TestFrame ReturnSyn(uint32 sequence) {
	TcpIp::TcpSegment syn = MakeSegment(returnPeer.port, returnListenPort, sequence, 0U, tcpSyn, 4096U);
	syn.maximumSegmentSize = 1460U;
	return PeerSegment(macB, macA, returnPeer.address, addressA, syn, 0x0A00U);
}


static std::size_t ReturnTcpFramesSince(const SimulatedLink& link, std::size_t from) {
	std::size_t count = 0U;
	for (std::size_t index = from; index < link.SentCount(); index++) {
		if (SentIsTcp(link, index)) {
			count++;
		}
	}

	return count;
}


static void SecondSynInSynReceivedReturnsToListen() {
	std::printf("second SYN in SYN-RECEIVED\n");
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	ReturnToListen host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	TcpIp::TcpListener listener = host.ListenTcp(returnListenPort).Value();
	LearnPeer(host, link, returnPeer, macB);

	VHAL_CHECK(Deliver(link, ReturnSyn(returnPeerIsn)));
	host.Poll();
	const uint32 ourIsn = SentSequence(link, LastSentTcpIndex(link));
	VHAL_CHECK_EQ(SentFlags(link, LastSentTcpIndex(link)), static_cast<uint8>(tcpSyn | tcpAck));

	// The second SYN has a new number inside the window (RCV.NXT is returnPeerIsn + 1). It is returned to LISTEN and dropped: no frame.
	std::size_t from = link.SentCount();
	VHAL_CHECK(Deliver(link, ReturnSyn(returnPeerIsn + 1U)));
	host.Poll();
	VHAL_CHECK_EQ(ReturnTcpFramesSince(link, from), 0U);

	// The first SYN,ACK's ACK finds no connection, so the stack resets it at the acknowledgment number.
	from = link.SentCount();
	VHAL_CHECK(Deliver(link, PeerFrame(returnPeer, macB, macA, addressA, returnListenPort, returnPeerIsn + 1U, ourIsn + 1U, tcpAck, 4096U)));
	host.Poll();
	VHAL_CHECK_EQ(ReturnTcpFramesSince(link, from), 1U);
	VHAL_CHECK((SentFlags(link, LastSentTcpIndex(link)) & tcpRst) != 0U);
	VHAL_CHECK_EQ(SentSequence(link, LastSentTcpIndex(link)), ourIsn + 1U);
	VHAL_CHECK_EQ(host.AcceptTcp(listener).Error(), ResultStatus::timeout);

	// The peer's retry of its SYN now opens a new connection: a SYN,ACK for the new number.
	from = link.SentCount();
	VHAL_CHECK(Deliver(link, ReturnSyn(returnPeerIsn + 1U)));
	host.Poll();
	VHAL_CHECK_EQ(ReturnTcpFramesSince(link, from), 1U);
	VHAL_CHECK_EQ(SentFlags(link, LastSentTcpIndex(link)), static_cast<uint8>(tcpSyn | tcpAck));
	VHAL_CHECK_EQ(SentAcknowledgment(link, LastSentTcpIndex(link)), returnPeerIsn + 2U);
}


int main() {
	SecondSynInSynReceivedReturnsToListen();
	return VhalCheck::Finish("TestTcpPassiveSynInSynReceived");
}
