#include <Adapter/SocketListenerAdapter.h>
#include <System/System.h>


// The images of the HTTP size probe need the definitions that the probe leaves out: a listener that never accepts, and the tick
// that GetTick32 reads. The probe objects hold none of them, so the row of the table is unchanged by this file.
class SizeListener : public SocketListenerAdapter {
public:
	Result<SocketAdapter *> Accept() override {
		return Err<ResultStatus>(ResultStatus::timeout);
	}


	Result<uint16> GetLocalPort() override {
		return Err<ResultStatus>(ResultStatus::notSupported);
	}


	ResultStatus Close() override {
		return ResultStatus::ok;
	}


protected:
	ResultStatus Initialization() override {
		return ResultStatus::ok;
	}
};


SizeListener sizeListener;
SocketListenerAdapter& probeListener = sizeListener;

volatile uint32 System::tickLow = 0U;


int main() {
	return 0;
}
