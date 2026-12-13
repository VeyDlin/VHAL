#include "InterfaceTestSupport.h"
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cstddef>


// The interface fed with frames in the form a desktop OS sends them: an ARP request of 42 bytes with no padding, then an echo request of 74
// bytes from Windows, with TTL 128 and 32 bytes of data. The replies are checked byte for byte. The vectors are in InterfaceVectors.h.
using namespace InterfaceTest;


static void AnswersTheCapturedArpRequestAndEchoRequest() {
	simulatedNowMs = 0U;
	SimulatedLink link(macA);
	Host host(link);
	VHAL_CHECK_EQ(host.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK_EQ(link.SentCount(), 1U);

	// The desktop asks who has 192.168.1.10. The request is answered, and the desktop is learned from it.
	VHAL_CHECK_EQ(link.Inject(TcpIpInterfaceVectors::capturedArpRequest), ResultStatus::ok);
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), 2U);
	ExpectSent("reply to the captured ARP request", link, 1, TcpIpInterfaceVectors::capturedArpReply);

	// The desktop pings A. Its MAC is in the cache, so the reply goes out at once, with no ARP request before it.
	VHAL_CHECK_EQ(link.Inject(TcpIpInterfaceVectors::capturedEchoRequest), ResultStatus::ok);
	host.Poll();
	VHAL_CHECK_EQ(link.SentCount(), 3U);
	ExpectSent("echo reply to the captured echo request", link, 2, TcpIpInterfaceVectors::capturedEchoReply);
	VHAL_CHECK_EQ(link.QueuedCount(), 0U);
}


int main() {
	AnswersTheCapturedArpRequestAndEchoRequest();
	return VhalCheck::Finish("TestInterfaceCapture");
}
