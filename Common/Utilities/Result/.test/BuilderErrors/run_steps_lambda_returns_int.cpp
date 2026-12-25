// expect: every step must return ResultStatus
#include <Utilities/Result/Result.h>

void Build() {
	ResultStatus status = RunSteps([] {
		return 1;
	}, [] {
		return ResultStatus::ok;
	});
	(void)status;
}
