#include <Utilities/Result/Result.h>
#include <cstdio>


namespace {


int failures = 0;


void Expect(bool condition, const char* name) {
	if (!condition) {
		std::printf("FAILED: %s\n", name);
		failures++;
	}
}


// Records the steps that ran, in order. Each step returns the status it was given.
struct Driver {
	uint8 order[8] = {};
	uint8 count = 0;
	ResultStatus statusA = ResultStatus::ok;
	ResultStatus statusB = ResultStatus::ok;
	ResultStatus statusC = ResultStatus::ok;
	ResultStatus checkStatus = ResultStatus::ok;

	void Record(uint8 step) {
		order[count++] = step;
	}

	ResultStatus A() {
		Record(1);
		return statusA;
	}

	ResultStatus B() {
		Record(2);
		return statusB;
	}

	ResultStatus C() {
		Record(3);
		return statusC;
	}

	ResultStatus Check() const {
		return checkStatus;
	}

	void Nothing() {
		Record(4);
	}
};


ResultStatus FreeStep(Driver& driver) {
	driver.Record(5);
	return driver.statusB;
}


ResultStatus Okay() {
	return ResultStatus::ok;
}


void MemberStepsRunInOrder() {
	Driver driver;
	ResultStatus status = RunSteps(driver, &Driver::A, &Driver::B, &Driver::C);
	Expect(status == ResultStatus::ok, "steps that are all ok give ok");
	Expect(driver.count == 3 && driver.order[0] == 1 && driver.order[1] == 2 && driver.order[2] == 3, "member steps run in order");
}


void FirstFailureIsReturnedAndTheRestDoNotRun() {
	Driver driver;
	driver.statusB = ResultStatus::busy;
	driver.statusC = ResultStatus::timeout;
	ResultStatus status = RunSteps(driver, &Driver::A, &Driver::B, &Driver::C);
	Expect(status == ResultStatus::busy, "the first failing status is returned, not a later one");
	Expect(driver.count == 2, "the steps after a failure do not run");
}


void FailureOfTheFirstStepRunsNothingElse() {
	Driver driver;
	driver.statusA = ResultStatus::notReady;
	ResultStatus status = RunSteps(driver, &Driver::A, &Driver::B);
	Expect(status == ResultStatus::notReady, "a failing first step is returned");
	Expect(driver.count == 1, "no step runs after a failing first step");
}


void ConstMemberFreeFunctionAndLambdaStepsWithAContext() {
	Driver driver;
	driver.checkStatus = ResultStatus::ok;
	ResultStatus status = RunSteps(driver, &Driver::Check, FreeStep, [](Driver& target) -> ResultStatus {
		target.Record(6);
		return ResultStatus::ok;
	});
	Expect(status == ResultStatus::ok, "const member, free function and lambda steps give ok");
	Expect(driver.count == 2 && driver.order[0] == 5 && driver.order[1] == 6, "free and lambda steps ran in order");

	driver.checkStatus = ResultStatus::notFound;
	status = RunSteps(driver, &Driver::Check, FreeStep);
	Expect(status == ResultStatus::notFound, "a const member step returns its status");
	Expect(driver.count == 2, "the free function does not run after a const member failure");
}


void SingleStepRunsOnce() {
	Driver driver;
	ResultStatus status = RunSteps(driver, &Driver::A);
	Expect(status == ResultStatus::ok, "one ok step gives ok");
	Expect(driver.count == 1, "a single step runs once");
}


void NoArgumentLambdasRunUntilTheFirstFailure() {
	int calls = 0;
	ResultStatus status = RunSteps(
		[&calls]() -> ResultStatus {
			calls++;
			return ResultStatus::ok;
		},
		[&calls]() -> ResultStatus {
			calls++;
			return ResultStatus::busy;
		},
		[&calls]() -> ResultStatus {
			calls++;
			return ResultStatus::ok;
		});
	Expect(status == ResultStatus::busy, "a lambda without arguments gives its failing status");
	Expect(calls == 2, "lambdas after the failing one do not run");
}


void NoArgumentFunctionsAreSteps() {
	ResultStatus status = RunSteps(&Okay, &Okay);
	Expect(status == ResultStatus::ok, "function pointers without arguments give ok");
}


void EmptySequenceIsOk() {
	Expect(RunSteps() == ResultStatus::ok, "a sequence without steps is ok");
}


void StatusOfTheLastStepIsReturned() {
	Driver driver;
	driver.statusC = ResultStatus::overheat;
	Expect(RunSteps(driver, &Driver::A, &Driver::B, &Driver::C) == ResultStatus::overheat, "a failing last step is returned");
}


} // namespace


int main() {
	MemberStepsRunInOrder();
	FirstFailureIsReturnedAndTheRestDoNotRun();
	FailureOfTheFirstStepRunsNothingElse();
	ConstMemberFreeFunctionAndLambdaStepsWithAContext();
	SingleStepRunsOnce();
	NoArgumentLambdasRunUntilTheFirstFailure();
	NoArgumentFunctionsAreSteps();
	EmptySequenceIsOk();
	StatusOfTheLastStepIsReturned();

	if (failures != 0) {
		std::printf("%d RunSteps check(s) failed\n", failures);
		return 1;
	}

	std::printf("TestRunSteps: all checks passed\n");
	return 0;
}
