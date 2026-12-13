// expect: a double field is not in version 1
#include <Protocols/Vub/Requests/Commands.h>
#include <array>


enum class SnippetCommand : uint8 {
	start = 0x12
};


struct SnippetBody {
	std::array<double, 2> steps{};
};


namespace Vub {

template<>
struct BodyOf<SnippetBody> {
	static consteval auto Layout() {
		return Fields<SnippetBody>().Field<&SnippetBody::steps>();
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
