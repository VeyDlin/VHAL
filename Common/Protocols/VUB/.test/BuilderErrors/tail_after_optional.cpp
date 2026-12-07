// expect: a body with a Tail has no Optional field: the Tail is the last field
#include <Protocols/VUB/Requests/Commands.h>


enum class SnippetCommand : uint8 {
	start = 0x12
};


struct SnippetBody {
	uint8 kind = 0;
	uint8 extra = 0;
	std::array<uint8, 4> data{};
	uint8 size = 0;
};


namespace VUB {

template<>
struct BodyOf<SnippetBody> {
	static consteval auto Layout() {
		return Fields<SnippetBody>()
			.Field<&SnippetBody::kind>()
			.Optional<&SnippetBody::extra>()
			.Tail<&SnippetBody::data, &SnippetBody::size>();
	}
};

}


using Set = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<SnippetCommand::start>()
			.Request<SnippetBody>()
			.NoReply();
}>;


static_assert(Set::commandCount == 1);
