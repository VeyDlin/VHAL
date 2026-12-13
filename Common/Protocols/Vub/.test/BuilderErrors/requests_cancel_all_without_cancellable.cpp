// expect: CancelAll needs a command that is Cancellable()
#include <Protocols/Vub/Layer/Requests.h>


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


using Layer = Vub::Requests<Set, Vub::Handlers<>>;


void CancelEverything(Layer::Handle handle) {
	(void)handle.CancelAll();
}
