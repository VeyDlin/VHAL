// expect: WhileDown(Vub::Down::Fail) needs
#include "SnippetSupport.h"


// Nothing in this chain can report the link down: the link has no ReportsState() and no layer reports its peer.
using Stack = Vub::Stack<+[] {
	return Vub::Builder()
		.Layer<TestLayer>()
		.Link<Vub::PacketEnd<64, 16>>()
		.MaxPayload(40)
		.WhileDown(Vub::Down::Fail)
		.OnReceive<&SnippetReceive>()
		.Clock<&SnippetClock>();
}>;


static_assert(Stack::count == 2);
