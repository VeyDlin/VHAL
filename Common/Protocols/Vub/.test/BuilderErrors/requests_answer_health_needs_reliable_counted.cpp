// expect: add Counted() to the Reliable layer
#include "SnippetSupport.h"
#include <Protocols/Vub/Layer/Reliable.h>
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


// A health reply's counters include Reliable's resends and peer restarts. Reliable below the layer is not Counted(), so the stack refuses it.
using Stack = Vub::Stack<+[] {
	return Vub::Builder()
		.CountDrops()
		.Layer<Vub::Requests<Set, Vub::Handlers<>>>().Counted().AnswerHealth<Vub::NoBody, &SnippetFill>()
		.Layer<Vub::ReliableOf<40, 4>>().Retries(3).TimeoutMs(200).Window(4)
		.Link<Vub::PacketEnd<64, 512>>()
		.MaxPayload(40)
		.HighWater()
		.OnReceive<&SnippetReceive>()
		.Clock<&SnippetClock>();
}>;


inline void BuildStack(Vub::PacketEnd<64, 512>& link) {
	Stack stack(link);
	(void)stack;
}
