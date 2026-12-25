// expect: BuilderFunction
#include "CommandErrorApp.h"

using Set = CommandSet<[](int) {
	return CommandSetBuilder()
		.Command("key", "press a key", &ErrKey, Argument<uint8>("code"));
}>;

static_assert(Set::CommandCount == 1);
