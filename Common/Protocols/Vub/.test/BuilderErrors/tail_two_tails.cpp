// expect: a body has at most one Tail
#include <Protocols/Vub/Requests/Commands.h>


enum class SnippetCommand : uint8 {
	start = 0x12
};


struct SnippetBody {
	uint8 kind = 0;
	std::array<uint8, 4> first{};
	uint8 firstSize = 0;
	std::array<uint8, 4> second{};
	uint8 secondSize = 0;
};


namespace Vub {

template<>
struct BodyOf<SnippetBody> {
	static consteval auto Layout() {
		return Fields<SnippetBody>()
			.Field<&SnippetBody::kind>()
			.Tail<&SnippetBody::first, &SnippetBody::firstSize>()
			.Tail<&SnippetBody::second, &SnippetBody::secondSize>();
	}
};

}


using Set = Vub::CommandSet<+[]() {
	return Vub::Commands()
		.Command<SnippetCommand::start>()
			.Request<SnippetBody>()
			.NoReply();
}>;


static_assert(Set::commandCount == 1);
