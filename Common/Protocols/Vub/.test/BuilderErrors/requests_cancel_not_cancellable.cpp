// expect: an OnCancel handler names a command that is not Cancellable()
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


void OnStopCancel(Vub::Ticket<Set, SnippetCommand::stop>);

using Handlers = Vub::Handlers<
	Vub::OnCancel<SnippetCommand::stop, &OnStopCancel>>;


static_assert(Vub::CheckHandlers<Set, Handlers>());
