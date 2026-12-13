// expect: an event has this id where a command is expected
#include <Protocols/Vub/Requests/Commands.h>


enum class SnippetEvent : uint8 {
	fault = 0x40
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


using Wrong = Vub::CommandOf<Set, SnippetEvent::fault>;


static_assert(Wrong::id == 0x40);
