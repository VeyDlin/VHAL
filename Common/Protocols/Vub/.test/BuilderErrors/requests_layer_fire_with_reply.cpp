// expect: Fire takes a command with no reply
#include <Protocols/Vub/Requests.h>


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
			.ReplyTimeoutMs(2000);
}>;


using Layer = Vub::RequestsOf<Set, Vub::Handlers<>, Vub::RequestsOptions{1, 0, 0}>;


inline void FireStop(Layer::Handle& handle) {
	(void)handle.Fire<SnippetCommand::stop>(Vub::NoBody{});
}
