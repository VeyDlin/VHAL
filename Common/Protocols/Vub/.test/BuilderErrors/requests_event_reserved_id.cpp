// expect: an event id is 0xF0 or more
#include <Protocols/Vub/Requests/Commands.h>


enum class SnippetEvent : uint8 {
	fault = 0xF1
};


using Set = Vub::CommandSet<+[]() {
	return Vub::Commands()
		.Event<SnippetEvent::fault>()
			.Body<Vub::NoBody>();
}>;


static_assert(Set::eventCount == 1);
