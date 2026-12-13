// expect: Ticket::Interim needs the command to be declared Interim()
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


// The handler of a command without Interim() calls Interim: the ticket has no interim call for this command.
inline void OnStop(Vub::Ticket<Set, SnippetCommand::stop> ticket) {
	(void)ticket.Interim(SnippetStatus::done);
}


using Handlers = Vub::Handlers<
	Vub::On<SnippetCommand::stop, &OnStop>>;


using Layer = Vub::RequestsOf<Set, Handlers, Vub::RequestsOptions{0, 1, 4}>;


inline void TakeOne(Layer& layer) {
	(void)layer.Take(Vub::Meta(), std::span<const uint8>());
}
