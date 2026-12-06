#include <VHAL.h>
#include <Adapter/IAdapter.h>
#include <cstdio>


// Host tests of IAdapter::Deinitialization(). FollowsContractAdapter does what a port does: it calls BeforeDeinitialization(),
// then its own part, then AfterDeinitialization(). The log records the order in which the three parts run. The tests check
// that the hooks run in that order, that a failing before-hook stops the call with its status, and that an adapter which
// does not override Deinitialization() returns notSupported and runs no hook.


namespace {


int failureCount = 0;
int callLog[8] = {};
int callCount = 0;


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestIAdapterDeinitialization.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


#define DEINIT_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)


// Logs one step of the call. The steps are numbered: 1 for the before-hook, 2 for the port's part, 3 for the after-hook.
void Record(int step) {
	if (callCount < 8) {
		callLog[callCount] = step;
	}

	callCount++;
}


void ResetLog() {
	callCount = 0;

	for (int index = 0; index < 8; index++) {
		callLog[index] = 0;
	}
}


class FollowsContractAdapter : public IAdapter {
public:
	ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		Record(2);

		return AfterDeinitialization();
	}


protected:
	ResultStatus Initialization() override {
		return ResultStatus::ok;
	}
};


class DefaultAdapter : public IAdapter {
protected:
	ResultStatus Initialization() override {
		return ResultStatus::ok;
	}
};


// The hooks run in the order before, the port's part, after.
void TestHooksRunInContractOrder() {
	ResetLog();
	FollowsContractAdapter adapter;
	adapter.beforePeripheryDeinitialization = []() -> ResultStatus {
		Record(1);
		return ResultStatus::ok;
	};
	adapter.afterPeripheryDeinitialization = []() -> ResultStatus {
		Record(3);
		return ResultStatus::ok;
	};

	IAdapter& base = adapter;
	DEINIT_EQ(base.Deinitialization(), ResultStatus::ok);
	DEINIT_EQ(callCount, 3);
	DEINIT_EQ(callLog[0], 1);
	DEINIT_EQ(callLog[1], 2);
	DEINIT_EQ(callLog[2], 3);
}


// A before-hook that fails stops the call with its status: the port's part and the after-hook do not run.
void TestFailingBeforeHookStopsCall() {
	ResetLog();
	FollowsContractAdapter adapter;
	adapter.beforePeripheryDeinitialization = []() -> ResultStatus {
		Record(1);
		return ResultStatus::busy;
	};
	adapter.afterPeripheryDeinitialization = []() -> ResultStatus {
		Record(3);
		return ResultStatus::ok;
	};

	IAdapter& base = adapter;
	DEINIT_EQ(base.Deinitialization(), ResultStatus::busy);
	DEINIT_EQ(callCount, 1);
	DEINIT_EQ(callLog[0], 1);
}


// An after-hook that fails is the status of the call. The port's part has already run.
void TestFailingAfterHookIsReturned() {
	ResetLog();
	FollowsContractAdapter adapter;
	adapter.afterPeripheryDeinitialization = []() -> ResultStatus {
		Record(3);
		return ResultStatus::error;
	};

	IAdapter& base = adapter;
	DEINIT_EQ(base.Deinitialization(), ResultStatus::error);
	DEINIT_EQ(callCount, 2);
	DEINIT_EQ(callLog[0], 2);
	DEINIT_EQ(callLog[1], 3);
}


// With no hooks set, the call is ok and the port's part still runs.
void TestUnsetHooksReturnOk() {
	ResetLog();
	FollowsContractAdapter adapter;

	IAdapter& base = adapter;
	DEINIT_EQ(base.Deinitialization(), ResultStatus::ok);
	DEINIT_EQ(callCount, 1);
	DEINIT_EQ(callLog[0], 2);
}


// An adapter that has not done its part returns notSupported, and no hook runs.
void TestDefaultReturnsNotSupported() {
	ResetLog();
	DefaultAdapter adapter;
	adapter.beforePeripheryDeinitialization = []() -> ResultStatus {
		Record(1);
		return ResultStatus::ok;
	};
	adapter.afterPeripheryDeinitialization = []() -> ResultStatus {
		Record(3);
		return ResultStatus::ok;
	};

	IAdapter& base = adapter;
	DEINIT_EQ(base.Deinitialization(), ResultStatus::notSupported);
	DEINIT_EQ(callCount, 0);
}


}


int main() {
	TestHooksRunInContractOrder();
	TestFailingBeforeHookStopsCall();
	TestFailingAfterHookIsReturned();
	TestUnsetHooksReturnOk();
	TestDefaultReturnsNotSupported();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestIAdapterDeinitialization: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestIAdapterDeinitialization: all checks passed\n");
	return 0;
}
