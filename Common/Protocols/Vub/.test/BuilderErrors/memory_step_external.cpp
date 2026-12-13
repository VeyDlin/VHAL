// expect: the memory step needs a policy whose storage is built with no arguments
#include "SnippetSupport.h"


using Stack = Vub::Stack<+[] {
	return Vub::Builder()
		.Memory<Memory::External>()
		.Layer<TestLayer>()
		.Link<Vub::PacketEnd<64, 16>>()
		.MaxPayload(40)
		.OnReceive<&SnippetReceive>()
		.Clock<&SnippetClock>();
}>;


static_assert(Stack::count == 2);
