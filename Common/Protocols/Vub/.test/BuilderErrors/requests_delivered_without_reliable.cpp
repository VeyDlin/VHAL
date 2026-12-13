// expect: an event with Delivered() needs Reliable below Requests
#include <Protocols/Vub/Requests.h>


enum class SnippetEvent : uint8 {
	alarm = 0x42
};


using Set = Vub::CommandSet<+[]() {
	return Vub::Commands()
		.Event<SnippetEvent::alarm>()
			.Body<Vub::NoBody>()
			.Delivered();
}>;


// The layer sits on a link with no Reliable below it: a Delivered event has no sequence to be sent with.
using Layer = Vub::RequestsOf<Set, Vub::Handlers<>, Vub::RequestsOptions{0, 0, 0, false}>;


inline void EmitAlarm(Layer& layer, const Vub::Outbox& outbox) {
	typename Layer::Handle handle(layer, outbox);
	(void)handle.template Emit<SnippetEvent::alarm>();
}
