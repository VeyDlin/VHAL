// expect: a one byte length holds packets of 255 bytes at most
#include "SnippetSupport.h"
#include <Protocols/Vub/Framing/LengthPrefix.h>


using Stack = Vub::Stack<+[] {
	return Vub::Builder()
		.Framing<Vub::LengthPrefix<1>>()
		.Link<Vub::StreamEnd<64, 16>>()
		.MaxPayload(300)
		.OnReceive<&SnippetReceive>()
		.Clock<&SnippetClock>();
}>;


static_assert(Stack::count == 2);
