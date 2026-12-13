// expect: a Fire command has no final
#include <Protocols/Vub/Requests/Handlers.h>


enum class SnippetCommand : uint8 {
	kick = 0x01
};


using Set = Vub::CommandSet<+[]() {
	return Vub::Commands()
		.Command<SnippetCommand::kick>()
			.Fire();
}>;


void OnKickResult(ResultStatus result);
static_assert(Vub::CheckFinal<Set, SnippetCommand::kick, &OnKickResult>());
