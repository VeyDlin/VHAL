#include "InterfaceTestSupport.h"
#include "../../.test/LoopbackLink.h"
#include <Protocols/Network/EthernetLink.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cstddef>


// The service handler through the interface: Interface::SetServiceHandler() hands the handler to the link and returns its status, and the
// handler runs when a frame arrives at the link. Interface::HasFrame() says whether a frame waits, and it takes nothing: the frame is still
// there for Poll().
using namespace InterfaceTest;


namespace {


struct ServiceCounter {
	uint32 calls = 0;
};


void CountService(void* context) {
	static_cast<ServiceCounter*>(context)->calls++;
}


EthernetLink::ServiceDelegate CounterDelegate(ServiceCounter& counter) {
	return EthernetLink::ServiceDelegate::FromRaw(&CountService, &counter);
}


// Test 1: the interface passes the handler to the link, which calls it when a frame arrives. A removed handler is not called.
void HandlerIsPassedToTheLink() {
	SimulatedLink link(macA);
	InterfaceType host(link);
	ServiceCounter counter;

	VHAL_CHECK_EQ(host.SetServiceHandler(CounterDelegate(counter)), ResultStatus::ok);
	VHAL_CHECK_EQ(link.Inject(TcpIpInterfaceVectors::echoRequestOtherMac), ResultStatus::ok);
	VHAL_CHECK_EQ(counter.calls, 1U);

	VHAL_CHECK_EQ(host.SetServiceHandler(EthernetLink::ServiceDelegate{}), ResultStatus::ok);
	VHAL_CHECK_EQ(link.Inject(TcpIpInterfaceVectors::echoRequestOtherMac), ResultStatus::ok);
	VHAL_CHECK_EQ(counter.calls, 1U);
}


// Test 2: a link without a service handler of its own answers notSupported, and the interface returns that answer.
void LinkWithoutServiceAnswersNotSupported() {
	LoopbackLink loopback;
	InterfaceType host(loopback);
	ServiceCounter counter;

	VHAL_CHECK_EQ(host.SetServiceHandler(CounterDelegate(counter)), ResultStatus::notSupported);
	VHAL_CHECK_EQ(host.SetServiceHandler(EthernetLink::ServiceDelegate{}), ResultStatus::notSupported);
}


// Test 3: HasFrame() is false with nothing received, true while a frame waits, and true again on the next ask: asking takes nothing. The
// frame counts as queued until Poll() takes it, and then HasFrame() is false.
void HasFrameSeesTheWaitingFrameWithoutTakingIt() {
	SimulatedLink link(macA);
	InterfaceType host(link);

	VHAL_CHECK(!host.HasFrame());
	VHAL_CHECK_EQ(link.Inject(TcpIpInterfaceVectors::echoRequestOtherMac), ResultStatus::ok);
	VHAL_CHECK(host.HasFrame());
	VHAL_CHECK(host.HasFrame());
	VHAL_CHECK_EQ(link.QueuedCount(), 1U);

	host.Poll();
	VHAL_CHECK(!host.HasFrame());
	VHAL_CHECK_EQ(link.QueuedCount(), 0U);
}


}


int main() {
	HandlerIsPassedToTheLink();
	LinkWithoutServiceAnswersNotSupported();
	HasFrameSeesTheWaitingFrameWithoutTakingIt();
	return VhalCheck::Finish("TestInterfaceService");
}
