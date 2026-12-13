// expect: an OnEvent handler is void(const Body&)
#include <Protocols/Vub/Requests/Handlers.h>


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


// The event's body is taken by const reference; a value of the wrong type is refused.
void OnFaultByValue(int code);

using Handlers = Vub::Handlers<
	Vub::OnEvent<SnippetEvent::fault, &OnFaultByValue>>;


static_assert(Vub::CheckHandlers<Set, Handlers>());
