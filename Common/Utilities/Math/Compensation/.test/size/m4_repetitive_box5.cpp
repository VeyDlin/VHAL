// Repetitive compensation with a period of 200 samples and a five-tap moving average, Cortex-M4 with the single-precision FPU. The object is
// static, so its memory is counted in RAM.
#include <Utilities/Math/Compensation/Repetitive/Repetitive.h>


using Repetitive = Compensation::Repetitive<+[] {
	return Compensation::RepetitiveBuilder<float>().Period(200).QFilter(5).Learning(0.5f);
}>;


float SizeRun(float error, float dt) {
	static Repetitive repetitive;
	return repetitive.Process(error) + dt;
}
