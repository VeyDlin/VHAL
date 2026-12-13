// expect: Vub::Crc takes a CRC type of the shared CRC library
#include "SnippetSupport.h"
#include <Protocols/Vub/Transform/Crc.h>


// A type that is not a Checksum::Crc: the transform refuses it, and the message names the type to pass.
struct NotCrc {
};


using Stack = Vub::Stack<+[] {
	return Vub::Builder()
		.Transform<Vub::Crc<NotCrc>>()
		.Link<Vub::PacketEnd<64, 16>>()
		.MaxPayload(40)
		.OnReceive<&SnippetReceive>()
		.Clock<&SnippetClock>();
}>;


static_assert(Stack::count == 2);
