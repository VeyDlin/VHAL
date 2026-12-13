// expect: two events have the same id value
#include <Protocols/Vub/Requests/Commands.h>


enum class SnippetEvent : uint8 {
	fault = 0x40,
	tick = 0x40
};


using Set = Vub::CommandSet<+[]() {
	return Vub::Commands()
		.Event<SnippetEvent::fault>()
			.Body<Vub::NoBody>()
		.Event<SnippetEvent::tick>()
			.Body<Vub::NoBody>();
}>;


static_assert(Set::eventCount == 2);
