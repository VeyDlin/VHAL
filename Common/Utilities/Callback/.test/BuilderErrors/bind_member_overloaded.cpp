// expect: unable to deduce 'auto'
#include <Utilities/Callback/Delegate.h>

struct EventLog {
	void OnEvent(int value);
	void OnEvent(double value);
};

void Build(EventLog* log) {
	auto bound = Callback::BindMember<&EventLog::OnEvent>(log);
	(void)bound;
}
