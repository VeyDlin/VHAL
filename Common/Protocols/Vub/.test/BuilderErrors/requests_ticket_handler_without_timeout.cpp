// expect: the command needs TicketTimeoutMs
#include <Protocols/Vub/Requests/Handlers.h>


enum class SnippetCommand : uint8 {
	stop = 0x13
};

enum class SnippetStatus : uint8 {
	done = 0
};


using Set = Vub::CommandSet<+[]() {
	return Vub::Commands()
		.Command<SnippetCommand::stop>()
			.Reply<SnippetStatus>();
}>;


// The device takes a ticket for the stop command, and the stop command declares no TicketTimeoutMs: the device could hold the slot for ever.
void OnStop(Vub::Ticket<Set, SnippetCommand::stop>);

using Handlers = Vub::Handlers<
	Vub::On<SnippetCommand::stop, &OnStop>>;


static_assert(Vub::CheckHandlers<Set, Handlers>());
