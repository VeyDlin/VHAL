// expect: a ping handler has the signature void (ResultStatus, uint32)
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


// The ping handler takes the result only: a ping's handler also gets the round trip.
inline void OnPingResult(ResultStatus) {
}


using Layer = Vub::RequestsOf<Set, Vub::Handlers<>, Vub::RequestsOptions{.open = 1, .ping = true, .pingPadding = 16}>;


inline void SendPing(Layer::Handle& handle) {
	(void)handle.Ping<&OnPingResult>(0);
}
