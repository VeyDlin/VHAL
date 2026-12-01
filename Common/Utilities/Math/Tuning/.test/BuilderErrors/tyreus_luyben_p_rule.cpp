// expect: Tyreus-Luyben has no proportional-only rule: use PI or PID
#include <Utilities/Math/Tuning/Rule.h>


// The chart gives no P form of the Tyreus-Luyben rule, so asking for one is refused at compile time.
void Request() {
	Tuning::Gains<float, Tuning::Form::P> gains = Tuning::Rule::TyreusLuyben<float, Tuning::Form::P>(4.0f, 10.0f);
	static_cast<void>(gains);
}
