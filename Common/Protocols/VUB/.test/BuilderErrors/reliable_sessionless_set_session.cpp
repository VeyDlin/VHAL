// expect: SetSession() on a sessionless Reliable
#include "SnippetSupport.h"
#include <Protocols/VUB/Layer/Reliable.h>


// A sessionless layer keeps no session, so it has no boot value to take: calling SetSession on it is refused at compile time.
using Stack = VUB::Stack<+[] {
	return VUB::Builder()
		.Layer<VUB::ReliableOf<32, 4>>().Sessionless()
		.Link<VUB::PacketEnd<64, 16>>()
		.OnReceive<&SnippetReceive>()
		.Clock<&SnippetClock>();
}>;


void GiveSession(Stack& stack) {
	stack.template Find<VUB::ReliableOf<32, 4>>().SetSession(0x1234);
}


static_assert(Stack::count == 2);
