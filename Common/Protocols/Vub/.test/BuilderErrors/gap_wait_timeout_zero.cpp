// expect: WaitTimeoutUs() needs a timeout above 0
#include "SnippetSupport.h"
#include <Protocols/Vub/Framing/Gap.h>


using Stack = Vub::Stack<+[] {
	return Vub::Builder()
		.Framing<Vub::Gap>()
		.GapUs(1750)
		.WaitTimeoutUs(0)
		.Link<Vub::StreamEnd<64, 16>>()
		.MaxPayload(40)
		.OnReceive<&SnippetReceive>()
		.Clock<&SnippetClock>();
}>;


static_assert(Stack::count == 2);
