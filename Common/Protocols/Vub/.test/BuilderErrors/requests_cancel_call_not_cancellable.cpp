// expect: Cancel names a command that is not Cancellable()
#include <Protocols/Vub/Layer/Requests.h>


enum class SnippetCommand : uint8 {
	start = 0x12,
	stop = 0x13
};

enum class SnippetStatus : uint8 {
	done = 0
};


using Set = Vub::CommandSet<+[]() {
	return Vub::Commands()
		.Command<SnippetCommand::start>()
			.Reply<SnippetStatus>()
			.Cancellable()
		.Command<SnippetCommand::stop>()
			.Reply<SnippetStatus>();
}>;


using Layer = Vub::Requests<Set, Vub::Handlers<>>;


void CancelStop(Layer::Handle handle, Vub::RequestId id) {
	(void)handle.Cancel<SnippetCommand::stop>(id);
}
