// expect: Send needs requester slots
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


inline void OnStopFinal(const Vub::Final<SnippetStatus, Vub::NoBody>&) {
}


// No Open(n): the layer has no requester slots, so a Send has no slot to take.
using Layer = Vub::RequestsOf<Set, Vub::Handlers<>, Vub::RequestsOptions{0, 0, 0}>;


inline void SendStop(Layer::Handle& handle) {
	(void)handle.Send<SnippetCommand::stop, &OnStopFinal>(Vub::NoBody{});
}
