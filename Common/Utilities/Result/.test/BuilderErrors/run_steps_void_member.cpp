// expect: every step must return ResultStatus
#include <Utilities/Result/Result.h>

struct Driver {
	void Nothing() {
	}
};

void Build(Driver& driver) {
	ResultStatus status = RunSteps(driver, &Driver::Nothing);
	(void)status;
}
