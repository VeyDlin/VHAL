// expect: a block needs time and the chain has no clock
#include "SnippetSupport.h"
#include <Protocols/Vub/Framing/Gap.h>


using Stack = Vub::Stack<+[] {
	return Vub::Builder()
		.Framing<Vub::Gap>()
		.GapUs(1750)
		.Link<Vub::StreamEnd<64, 16>>()
		.MaxPayload(40)
		.OnReceive<&SnippetReceive>();
}>;


static_assert(Stack::count == 2);
