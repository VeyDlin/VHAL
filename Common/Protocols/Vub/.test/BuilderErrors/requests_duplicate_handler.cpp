// expect: two handlers of one kind name the same command or event
#include <Protocols/Vub/Requests/Handlers.h>


enum class SnippetCommand : uint8 {
	reset = 0x14
};


using Set = Vub::CommandSet<+[]() {
	return Vub::Commands()
		.Command<SnippetCommand::reset>()
			.NoReply();
}>;


void OnResetA();
void OnResetB();

using Handlers = Vub::Handlers<
	Vub::On<SnippetCommand::reset, &OnResetA>,
	Vub::On<SnippetCommand::reset, &OnResetB>>;


static_assert(Vub::CheckHandlers<Set, Handlers>());
