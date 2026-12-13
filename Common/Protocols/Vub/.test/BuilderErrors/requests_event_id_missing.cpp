// expect: no event of the set has this id
#include <Protocols/Vub/Requests/Commands.h>


enum class SnippetEvent : uint8 {
	fault = 0x40,
	tick = 0x41
};


struct SnippetBody {
	uint8 value = 0;
};


namespace Vub {

template<>
struct BodyOf<SnippetBody> {
	static consteval auto Layout() {
		return Fields<SnippetBody>().Field<&SnippetBody::value>();
	}
};

}


using Set = Vub::CommandSet<+[]() {
	return Vub::Commands()
		.Event<SnippetEvent::fault>()
			.Body<SnippetBody>();
}>;


using Missing = Vub::EventOf<Set, SnippetEvent::tick>;


static_assert(Missing::id == 0x41);
