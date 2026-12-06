#include <VHAL.h>
#include <lwip/sockets.h>
#include <lwip/netdb.h>
#include <esp_netif.h>
#include <esp_idf_version.h>
#include <esp_tls.h>
#include <esp_crt_bundle.h>
#include <sdkconfig.h>
#include <Adapter/Port/ESP32/Common/SocketAdapterESP.h>
#include <cstdio>
#include <string>
#include <vector>

// Host tests for Deinitialization() on the ESP32 socket adapter, against the lwIP and esp-tls stand-ins in shim/. The adapter
// closes its connection, which is the lwIP socket of a TCP or UDP connection, or the esp-tls connection of a TLS one. Nothing
// else is released: the stack stays up. Afterwards every operation that returns a status refuses with noInit, Close() stays
// ok, and SetParameters() opens the adapter again.


namespace {


int failureCount = 0;
std::vector<std::string> hookLog;
const char *testHost = "example.test";


void ExpectTrue(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestSocketDeinitialization.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define SOCKET_TRUE(condition) ExpectTrue((condition), #condition, __LINE__)


void ResetStub() {
	socketStubRegistry = {};
	socketCallLog.clear();
	addrinfoLiveCount = 0;
	espTlsLiveCount = 0;
	hookLog.clear();
}


bool CallsAre(const std::vector<std::string>& expected) {
	if (socketCallLog.size() != expected.size()) {
		return false;
	}

	for (std::size_t i = 0; i < expected.size(); i++) {
		if (expected[i] != socketCallLog[i]) {
			return false;
		}
	}

	return true;
}


// Exposes the state the adapter keeps for its own checks.
class SocketProbe : public SocketAdapterESP {
public:
	IAdapter::PeripheryState State() const {
		return peripheryState;
	}
};


SocketAdapterESP::Parameters TcpParameters() {
	SocketAdapterESP::Parameters parameters;
	parameters.protocol = SocketAdapterESP::Protocol::Tcp;
	return parameters;
}


SocketAdapterESP::Parameters TlsParameters() {
	SocketAdapterESP::Parameters parameters;
	parameters.protocol = SocketAdapterESP::Protocol::Tls;
	return parameters;
}


// A TCP connection that is open; its lwIP descriptor is 3, the first one the stub hands out.
void SetUpOpenTcp(SocketProbe& socket) {
	SOCKET_TRUE(socket.SetParameters(TcpParameters()) == ResultStatus::ok);
	SOCKET_TRUE(socket.Open(testHost, 80) == ResultStatus::ok);
	SOCKET_TRUE(SocketStubIsOpen(3));
}


// A TLS connection that is open; its esp-tls connection owns the descriptor 3.
void SetUpOpenTls(SocketProbe& socket) {
	SOCKET_TRUE(socket.SetParameters(TlsParameters()) == ResultStatus::ok);
	SOCKET_TRUE(socket.Open(testHost, 443) == ResultStatus::ok);
	SOCKET_TRUE(SocketStubIsOpen(3));
	SOCKET_TRUE(espTlsLiveCount == 1);
}


// Deinitialization() closes the TCP socket and nothing else; the state becomes deinitialized and the socket is closed.
void TestDeinitializationClosesTheSocket() {
	ResetStub();
	SocketProbe socket;
	SetUpOpenTcp(socket);
	socketCallLog.clear();

	SOCKET_TRUE(socket.Deinitialization() == ResultStatus::ok);
	SOCKET_TRUE(CallsAre({ "lwip_close:3" }));
	SOCKET_TRUE(!SocketStubIsOpen(3));
	SOCKET_TRUE(!socket.IsOpen());
	SOCKET_TRUE(socket.State() == IAdapter::PeripheryState::deinitialized);
}


// Deinitialization() destroys the esp-tls connection, which closes its socket and frees it.
void TestDeinitializationDestroysTheTlsConnection() {
	ResetStub();
	SocketProbe socket;
	SetUpOpenTls(socket);
	socketCallLog.clear();

	SOCKET_TRUE(socket.Deinitialization() == ResultStatus::ok);
	SOCKET_TRUE(CallsAre({ "esp_tls_conn_destroy:3" }));
	SOCKET_TRUE(espTlsLiveCount == 0);
	SOCKET_TRUE(!SocketStubIsOpen(3));
	SOCKET_TRUE(!socket.IsOpen());
	SOCKET_TRUE(socket.State() == IAdapter::PeripheryState::deinitialized);
}


// After Deinitialization() the operations refuse with noInit and make no lwIP call. Close() stays ok and makes no call.
void TestOperationsRefuseAfterDeinitialization() {
	ResetStub();
	SocketProbe socket;
	SetUpOpenTcp(socket);
	SOCKET_TRUE(socket.Deinitialization() == ResultStatus::ok);
	socketCallLog.clear();

	uint8 payload[1] = { 0x41 };
	SOCKET_TRUE(socket.Open(testHost, 80) == ResultStatus::noInit);
	SOCKET_TRUE(socket.Resolve(testHost).IsErr());
	SOCKET_TRUE(socket.Resolve(testHost).Error() == ResultStatus::noInit);
	SOCKET_TRUE(socket.WriteByteArray(payload, 1) == ResultStatus::noInit);
	SOCKET_TRUE(socket.ReadByteArray(payload, 1).IsErr());
	SOCKET_TRUE(socket.ReadByteArray(payload, 1).Error() == ResultStatus::noInit);
	SOCKET_TRUE(socket.Close() == ResultStatus::ok);
	SOCKET_TRUE(socketCallLog.empty());
	SOCKET_TRUE(addrinfoLiveCount == 0);
}


// SetParameters() opens the adapter again: the next Open() reaches lwIP, and a write goes out.
void TestSetParametersWorksAgain() {
	ResetStub();
	SocketProbe socket;
	SetUpOpenTcp(socket);
	SOCKET_TRUE(socket.Deinitialization() == ResultStatus::ok);

	SOCKET_TRUE(socket.SetParameters(TcpParameters()) == ResultStatus::ok);
	SOCKET_TRUE(socket.State() == IAdapter::PeripheryState::initialized);
	SOCKET_TRUE(socket.Open(testHost, 80) == ResultStatus::ok);
	uint8 payload[1] = { 0x41 };
	SOCKET_TRUE(socket.WriteByteArray(payload, 1) == ResultStatus::ok);
	SOCKET_TRUE(SocketStubIsOpen(4));
}


// The before-hook sees the socket open and the state initialized. The after-hook sees it closed and the state deinitialized.
void TestHooksRunInOrder() {
	ResetStub();
	SocketProbe socket;
	SetUpOpenTcp(socket);

	socket.beforePeripheryDeinitialization = [&socket]() -> ResultStatus {
		hookLog.push_back(SocketStubIsOpen(3) ? "before:open" : "before:closed");
		SOCKET_TRUE(socket.State() == IAdapter::PeripheryState::initialized);
		return ResultStatus::ok;
	};
	socket.afterPeripheryDeinitialization = [&socket]() -> ResultStatus {
		hookLog.push_back(!SocketStubIsOpen(3) ? "after:closed" : "after:open");
		SOCKET_TRUE(socket.State() == IAdapter::PeripheryState::deinitialized);
		return ResultStatus::ok;
	};

	SOCKET_TRUE(socket.Deinitialization() == ResultStatus::ok);
	SOCKET_TRUE(hookLog.size() == 2);
	SOCKET_TRUE(hookLog.size() == 2 && hookLog[0] == "before:open");
	SOCKET_TRUE(hookLog.size() == 2 && hookLog[1] == "after:closed");
}


// A failing before-hook returns its status with the socket still open and the state unchanged.
void TestBeforeHookFailureChangesNothing() {
	ResetStub();
	SocketProbe socket;
	SetUpOpenTcp(socket);
	socket.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::error;
	};
	socketCallLog.clear();

	SOCKET_TRUE(socket.Deinitialization() == ResultStatus::error);
	SOCKET_TRUE(socketCallLog.empty());
	SOCKET_TRUE(SocketStubIsOpen(3));
	SOCKET_TRUE(socket.State() == IAdapter::PeripheryState::initialized);
	uint8 payload[1] = { 0x41 };
	SOCKET_TRUE(socket.WriteByteArray(payload, 1) == ResultStatus::ok);
}


// An initialized adapter's destructor closes its open socket. A never-initialized adapter that never opened anything makes no
// call, and a deinitialized one has nothing left to close.
void TestDestructorClosesAnInitializedSocket() {
	ResetStub();
	{
		SocketProbe neverInitialized;
	}
	SOCKET_TRUE(socketCallLog.empty());

	ResetStub();
	{
		SocketProbe initialized;
		SetUpOpenTcp(initialized);
		socketCallLog.clear();
	}
	SOCKET_TRUE(CallsAre({ "lwip_close:3" }));
	SOCKET_TRUE(!SocketStubIsOpen(3));

	ResetStub();
	{
		SocketProbe deinitialized;
		SetUpOpenTcp(deinitialized);
		SOCKET_TRUE(deinitialized.Deinitialization() == ResultStatus::ok);
		socketCallLog.clear();
	}
	SOCKET_TRUE(socketCallLog.empty());
}


// A socket opened without SetParameters() is not in the initialized state, but the destructor still closes it.
void TestDestructorClosesASocketOpenedWithoutSetParameters() {
	ResetStub();
	{
		SocketProbe socket;
		SOCKET_TRUE(socket.Open(testHost, 80) == ResultStatus::ok);
		SOCKET_TRUE(SocketStubIsOpen(3));
		socketCallLog.clear();
	}
	SOCKET_TRUE(CallsAre({ "lwip_close:3" }));
	SOCKET_TRUE(!SocketStubIsOpen(3));
}


}


int main() {
	TestDeinitializationClosesTheSocket();
	TestDeinitializationDestroysTheTlsConnection();
	TestOperationsRefuseAfterDeinitialization();
	TestSetParametersWorksAgain();
	TestHooksRunInOrder();
	TestBeforeHookFailureChangesNothing();
	TestDestructorClosesAnInitializedSocket();
	TestDestructorClosesASocketOpenedWithoutSetParameters();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestSocketDeinitialization: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestSocketDeinitialization: all checks passed\n");
	return 0;
}
