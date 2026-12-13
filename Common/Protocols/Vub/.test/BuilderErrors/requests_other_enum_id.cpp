// expect: no command of the set has this id
#include <Protocols/Vub/Requests/Commands.h>


enum class SnippetCommand : uint8 {
	reset = 0x14
};

// The same value in another enum: the type of the enum is part of the id.
enum class OtherCommand : uint8 {
	reset = 0x14
};


using Set = Vub::CommandSet<+[]() {
	return Vub::Commands()
		.Command<SnippetCommand::reset>()
			.NoReply();
}>;


using Wrong = Vub::CommandOf<Set, OtherCommand::reset>;


static_assert(Wrong::id == 0x14);
