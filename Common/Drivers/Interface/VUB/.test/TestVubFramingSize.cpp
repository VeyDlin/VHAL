#include "SimCheck.h"
#include "Chains.h"
#include <cstddef>


// The size of every chain of Chains.h is pinned at the value it had before the time-aware framings came in: the receive time of a
// byte is kept only for a chain whose framing uses time, so no other chain may grow. A change of one of these numbers is a change of
// the RAM of a chain, and it has to be made on purpose.
//
// The numbers follow the parts a chain builds: the receive buffer of a stream chain is the packet bound of its MaxPayload, and the send
// queue and the drop counters are built only where the chain asks for them (Chains.h gives its chains SendQueue(4) and CountDrops()).
// A chain with a layer also holds one flag for a layer's busy send (see the stack's layerHolds), which fits in the padding after the storage.
//
// The numbers changed when the queues and the byte rings became the shared PacketQueue and RingBuffer: each of them holds its capacity
// in the slots it needs, with no spare slot of the old index scheme, and a length takes one byte when the slot is 255 bytes or less.
// The chains are 48 to 56 bytes smaller than the numbers before, for that reason only.


// A stack of a chain of Chains.h is constant-initialized: constinit compiles only when its construction is a constant expression, so the
// stack needs no start-up code (the size program ConfigB.cpp has the same check).
VUB::Faults constinitFaults;
VUB::StreamWire<512> constinitWire(constinitFaults, 1);
StreamEnd constinitStreamLink(constinitWire);
constinit StreamStack constinitStreamStack(constinitStreamLink);


void TestChainSizesUnchanged() {
	SIM_EXPECT(sizeof(StreamStack) == 1128);
	SIM_EXPECT(sizeof(BeaconStack) == 1128);
	SIM_EXPECT(sizeof(PacketStack) == 832);
	SIM_EXPECT(sizeof(BulkStack) == 832);
	SIM_EXPECT(sizeof(ReportingStreamStack) == 904);
	SIM_EXPECT(sizeof(SilentStreamStack) == 880);
	SIM_EXPECT(sizeof(ReportingLengthStack) == 704);
	SIM_EXPECT(sizeof(FailingLengthStack) == 704);
	SIM_EXPECT(sizeof(FailingStreamStack) == 904);
	SIM_EXPECT(sizeof(ReportingPacketStack) == 624);
	SIM_EXPECT(sizeof(FailingPacketStack) == 624);
	SIM_EXPECT(sizeof(ProbeStack) == 832);
}


int main() {
	TestChainSizesUnchanged();
	return SimFinish("TestVubFramingSize");
}
