// expect: TcpIp: SocketPort needs a runner with Call and Wait
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/SocketPort.h>
#include <Utilities/DataTypes.h>


uint32 NowMs();
uint32 RandomWord();


inline constexpr auto BuildRunnerErrorStack() {
	return TcpIp::InterfaceBuilder().Clock<&NowMs>().Random<&RandomWord>().Tcp(1U);
}


using RunnerErrorStack = TcpIp::Interface<&BuildRunnerErrorStack>;


// A runner that has Call and no Wait: a port could not wait for the peer through it.
class CallOnlyRunner {
public:
	using StackType = RunnerErrorStack;
	static constexpr bool HasOwnThread = false;


	template <typename Function>
	auto Call(Function function) {
		static_cast<void>(function);
		return 0U;
	}
};


static_assert(sizeof(SocketPort<CallOnlyRunner>) > 0U);
