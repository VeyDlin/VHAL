// expect: add CountDrops() to the stack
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


// A layer that sends the drop counts and the high-water marks in its health reply, on a stack without CountDrops(): the counts would be
// zero, so the stack refuses to build. The high-water marks are given here, so the message names the drop counts.
using Stack = Vub::Stack<+[] {
	return Vub::Builder()
		.Layer<Vub::Requests<Set, Vub::Handlers<>>>().Counted().AnswerHealth<Vub::NoBody, &SnippetFill>()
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
