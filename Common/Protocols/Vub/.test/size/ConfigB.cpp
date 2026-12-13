// Configuration (b): a byte-stream link with COBS framing, MaxPayload(32) and the default ring.
#include "SizeWire.h"
#include <Protocols/Vub/Framing/Cobs.h>
#include <Protocols/Vub/Stack.h>


using SizeStack = Vub::Stack<+[] {
	return Vub::Builder()
		.Framing<Vub::Cobs>()
		.Link<SizeStreamLink>()
		.MaxPayload(32)
		.OnReceive<&SizeReceive>()
		.Clock<&SizeClock>();
}>;


SizeStreamLink sizeLink;
constinit SizeStack sizeStack(sizeLink);


void SizeRun() {
	SizeRunStream(sizeStack);
}
