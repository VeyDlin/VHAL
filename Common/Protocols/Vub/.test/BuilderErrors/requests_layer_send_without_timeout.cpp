// expect: a command with a reply needs ReplyTimeoutMs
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
			.Reply<SnippetStatus>();
}>;


inline void OnStopFinal(const Vub::Final<SnippetStatus, Vub::NoBody>&) {
}


using Layer = Vub::RequestsOf<Set, Vub::Handlers<>, Vub::RequestsOptions{1, 0, 0}>;


inline void SendStop(Layer::Handle& handle) {
	(void)handle.Send<SnippetCommand::stop, &OnStopFinal>(Vub::NoBody{});
}
