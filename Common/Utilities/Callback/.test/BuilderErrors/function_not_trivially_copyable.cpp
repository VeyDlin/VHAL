// expect: capture pointers or references
#include <Utilities/Callback/Function.h>
#include <string>

void Build() {
	std::string name = "device";
	Callback::Function<void()> log = [name]() {
		(void)name;
	};
	(void)log;
}
