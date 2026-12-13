// expect: a chain has two framings
#include "SnippetSupport.h"


using Stack = Vub::Stack<+[] {
	return Vub::Builder()
		.Layer<TestLayer>()
		.Framing<FlagFraming>()
		.Framing<FlagFraming>()
		.Link<Vub::StreamEnd<64, 16>>()
		.MaxPayload(40)
		.OnReceive<&SnippetReceive>()
		.Clock<&SnippetClock>();
}>;


static_assert(Stack::count == 4);
