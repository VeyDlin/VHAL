// expect: AnswerHealth needs this layer's Counted()
#include "SnippetSupport.h"
#include <Protocols/Vub/Requests.h>


enum class SnippetStatus : uint8 {
	done = 0
};


enum class SnippetCommand : uint8 {
	stop = 0x13
};


using Set = Vub::CommandSet<+[]() {
	return Vub::Commands()
		.Command<SnippetCommand::stop>()
			.Reply<SnippetStatus>()
			.ReplyTimeoutMs(2000);
}>;


void SnippetFill(Vub::NoBody&) {
}


// A layer that answers health requests with no Counted() on the layer: the reply's counters would have no refused, lateReplies or
// eventsLost to send, so the layer refuses to build.
using Stack = Vub::Stack<+[] {
	return Vub::Builder()
		.CountDrops()
		.Layer<Vub::Requests<Set, Vub::Handlers<>>>().AnswerHealth<Vub::NoBody, &SnippetFill>()
		.Link<Vub::PacketEnd<64, 512>>()
		.MaxPayload(8)
		.HighWater()
		.OnReceive<&SnippetReceive>()
		.Clock<&SnippetClock>();
}>;


inline void BuildStack(Vub::PacketEnd<64, 512>& link) {
	Stack stack(link);
	(void)stack;
}
