// expect: ReceiveRing() is zero
#include "SnippetSupport.h"


using Stack = Vub::Stack<+[] {
	return Vub::Builder()
		.Layer<TestLayer>()
		.Framing<FlagFraming>()
		.Link<Vub::StreamEnd<64, 16>>()
		.MaxPayload(40)
		.ReceiveRing(0)
		.OnReceive<&SnippetReceive>()
		.Clock<&SnippetClock>();
}>;


static_assert(Stack::count == 3);
