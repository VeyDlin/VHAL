// expect: an On handler of a NoReply or Fire command with no request body is void()
#include <Protocols/Vub/Requests/Handlers.h>


enum class SnippetCommand : uint8 {
	reset = 0x14
};


using Set = Vub::CommandSet<+[]() {
	return Vub::Commands()
		.Command<SnippetCommand::reset>()
			.NoReply();
}>;


// A NoReply command has no ticket: its handler takes nothing (the body, when it has one).
void OnResetWithTicket(Vub::Ticket<Set, SnippetCommand::reset>);

using Handlers = Vub::Handlers<
	Vub::On<SnippetCommand::reset, &OnResetWithTicket>>;


static_assert(Vub::CheckHandlers<Set, Handlers>());
