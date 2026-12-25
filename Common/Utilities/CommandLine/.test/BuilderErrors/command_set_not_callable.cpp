// expect: BuilderFunction
#include "CommandErrorApp.h"

using Set = CommandSet<5>;

static_assert(Set::CommandCount == 1);
