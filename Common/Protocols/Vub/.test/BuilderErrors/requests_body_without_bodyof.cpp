// expect: a request body type has no BodyOf
#include <Protocols/Vub/Requests/Commands.h>


enum class SnippetCommand : uint8 {
	start = 0x12
};


struct NoLayout {
	uint8 value = 0;
};


using Set = Vub::CommandSet<+[]() {
	return Vub::Commands()
		.Command<SnippetCommand::start>()
			.Request<NoLayout>()
			.NoReply();
}>;


static_assert(Set::commandCount == 1);
