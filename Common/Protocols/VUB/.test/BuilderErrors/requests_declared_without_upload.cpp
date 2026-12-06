// expect: Ticket::Declared needs the command to be declared Upload()
#include <Protocols/VUB/Layer/Requests.h>


enum class SnippetCommand : uint8 {
	read = 0x14
};

enum class SnippetStatus : uint8 {
	done = 0
};


using Set = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<SnippetCommand::read>()
			.Reply<SnippetStatus>()
			.Download()
			.TicketTimeoutMs(10000);
}>;


using ReadTicket = VUB::Ticket<Set, SnippetCommand::read>;


// Declared reads the size of an upload: a download has no such size, so the call is refused at build time.
void ReadDeclared(ReadTicket ticket) {
	(void)ticket.Declared();
}
