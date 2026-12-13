// expect: the layer serves a command and has no tickets
#include <Protocols/Vub/Requests.h>
#include <span>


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
			.ReplyTimeoutMs(2000)
			.TicketTimeoutMs(2000);
}>;


void OnStop(Vub::Ticket<Set, SnippetCommand::stop>);


using Handlers = Vub::Handlers<
	Vub::On<SnippetCommand::stop, &OnStop>>;


// Served, and given no Tickets(n): the default is 0, so a request has no ticket to be held in.
using Layer = Vub::RequestsOf<Set, Handlers>;


inline void TakeOne(Layer& layer) {
	(void)layer.Take(Vub::Meta(), std::span<const uint8>());
}
