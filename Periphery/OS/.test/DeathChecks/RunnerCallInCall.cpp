// expect: a second lock of a mutex by its owner, with no time-out
#include <Protocols/Network/EthernetLink.h>
#include <Protocols/Network/TcpIp/RtosRunner.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>


// A function given to Call calls the runner again. The runner holds its lock for the outer call, so the inner call locks it a second time with no
// time-out: the port prints its message and aborts. The program must not return.
namespace {


struct FakeStack {
	void Poll() {
	}


	bool HasFrame() {
		return false;
	}


	uint32 Now() const {
		return 0U;
	}


	uint32 MillisecondsToDeadline() const {
		return Ticks::NoDeadline;
	}


	ResultStatus SetServiceHandler(EthernetLink::ServiceDelegate handler) {
		static_cast<void>(handler);
		return ResultStatus::notSupported;
	}
};


}


int main() {
	FakeStack stack;
	RtosRunner<FakeStack, 512U> runner(stack);
	runner.Call([&runner](FakeStack& given) -> uint32 {
		static_cast<void>(given);
		return runner.Call([](FakeStack& inner) -> uint32 {
			static_cast<void>(inner);
			return 0U;
		});
	});
	return 0;
}
