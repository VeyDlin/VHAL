// expect: BindMember takes a pointer to a non-static member function
#include <Utilities/Callback/Delegate.h>

struct EventLog {
};

void OnFree(int value);

void Build(EventLog* log) {
	auto bound = Callback::BindMember<&OnFree>(log);
	(void)bound;
}
