// expect: Ticket::Declared needs the command to be declared Upload()
#include <Protocols/Vub/Layer/Requests.h>


enum class SnippetCommand : uint8 {
	read = 0x14
};

enum class SnippetStatus : uint8 {
	done = 0
};


using Set = Vub::CommandSet<+[]() {
	return Vub::Commands()
		.Command<SnippetCommand::read>()
			.Reply<SnippetStatus>()
			.Download()
			.TicketTimeoutMs(10000);
}>;


using ReadTicket = Vub::Ticket<Set, SnippetCommand::read>;


// Declared reads the size of an upload: a download has no such size, so the call is refused at build time.
void ReadDeclared(ReadTicket ticket) {
	(void)ticket.Declared();
}
