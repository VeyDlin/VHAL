// expect: a Tail's size member is too narrow for the length of its data
#include <Protocols/Vub/Requests/Commands.h>


enum class SnippetCommand : uint8 {
	start = 0x12
};


struct SnippetBody {
	uint8 kind = 0;
	std::array<uint8, 300> data{};
	uint8 size = 0;
};


namespace Vub {

template<>
struct BodyOf<SnippetBody> {
	static consteval auto Layout() {
		return Fields<SnippetBody>()
			.Field<&SnippetBody::kind>()
			.Tail<&SnippetBody::data, &SnippetBody::size>();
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
