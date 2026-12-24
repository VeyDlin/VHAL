#include "TapInteropSupport.h"
#include <Adapter/SocketAdapter.h>
#include <Adapter/SocketListenerAdapter.h>
#include <Protocols/Network/Http/HttpClient.h>
#include <Protocols/Network/Http/HttpExchange.h>
#include <Protocols/Network/Http/HttpRoutes.h>
#include <Protocols/Network/Http/HttpServer.h>
#include <Protocols/Network/TcpIp/CooperativeRunner.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/SocketListenerPort.h>
#include <Protocols/Network/TcpIp/SocketPort.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Memory/Heap.h>
#include <Utilities/Memory/IAllocator.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <array>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#ifdef __linux__
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif


// The HTTP client and server of the stack against real programs over the TAP device of TestTapInterop.cpp (see TapInteropSupport.h). Our
// HttpServer answers curl of the container: a GET, a POST of 1 MB, ten requests over one connection, and eight curl processes at once. Our
// HttpClient reads 1 MB from python3 -m http.server. Each program is a child process, and the stack and the HTTP server are polled while the
// child runs. A program that is not installed is skipped with a VHAL_SKIP line, and the other cases still run.

#ifdef __linux__
namespace TapHttpInteropTest {


using TapInteropTest::ourAddress;
using TapInteropTest::netmask24;
using TapInteropTest::MonotonicMs;
using TapInteropTest::Pause;
using TapInteropTest::Expired;


inline constexpr uint16 serverPort = 8080U;
inline constexpr uint16 pythonPort = 8000U;
inline constexpr uint32 backlog = 8U;
inline constexpr std::size_t uploadBytes = 1048576U;
inline constexpr uint32 serveLimitMs = 60000U;
inline constexpr uint32 heapBytes = 65536U;
inline constexpr uint32 fnvOffset = 2166136261U;
inline constexpr uint32 fnvPrime = 16777619U;
inline constexpr const char *workDirectory = "/tmp/vhal-tap-http";
inline constexpr const char *serverUrl = "http://10.200.0.2:8080";
inline constexpr const char *pythonUrl = "http://10.200.0.1:8000/big.bin";


// The random source of the initial sequence numbers: a xorshift generator from a fixed seed, so a run is repeatable.
uint32 TapRandom() {
	static uint32 state = 0x2545F491U;
	state ^= state << 13U;
	state ^= state >> 17U;
	state ^= state << 5U;
	return state;
}


inline constexpr auto BuildTapStack() {
	return TcpIp::InterfaceBuilder().Clock<&TapInteropTest::MonotonicMs>().Random<&TapRandom>().Tcp(16U, 2048U, 2048U).TcpListeners(1U).Statistics();
}


using TapStack = TcpIp::Interface<&BuildTapStack>;
using TapStackRunner = CooperativeRunner<TapStack>;
using TapListener = SocketListenerPort<TapStackRunner, 4>;
using TapPort = SocketPort<TapStackRunner>;


// The upload of the server: the count and the FNV-1a sum of the bytes that arrived, which the answer reports.
uint32 uploadSum = fnvOffset;
std::size_t uploadCount = 0U;


void AddToUpload(std::span<const uint8> piece) {
	for (uint8 byte : piece) {
		uploadSum = (uploadSum ^ static_cast<uint32>(byte)) * fnvPrime;
	}

	uploadCount = uploadCount + piece.size();
}


// The answer waits for the whole body, so the count and the sum cover every byte the client sent.
void AnswerUpload(HttpExchange& exchange) {
	std::array<char, 48> text{};
	int length = std::snprintf(text.data(), text.size(), "count=%zu sum=%08x", uploadCount, static_cast<unsigned>(uploadSum));
	exchange.Respond(200U, std::string_view(text.data(), static_cast<std::size_t>(length)));
}


void UploadHandler(HttpExchange& exchange) {
	uploadSum = fnvOffset;
	uploadCount = 0U;
	exchange.ReceiveBody(&AddToUpload);
	exchange.RespondLater(&AnswerUpload);
}


void HelloHandler(HttpExchange& exchange) {
	exchange.Respond(200U, "hello");
}


using Routes = HttpRouteSet<+[]() {
	return HttpRouteBuilder()
		.Get("/hello", &HelloHandler)
		.Post("/upload", &UploadHandler);
}>;


using TapServer = HttpServer<Routes, 4, 256, 256>;


// The FNV-1a sum of bytes, as the server computes it.
uint32 Checksum(std::span<const uint8> bytes) {
	uint32 sum = fnvOffset;
	for (uint8 byte : bytes) {
		sum = (sum ^ static_cast<uint32>(byte)) * fnvPrime;
	}

	return sum;
}


// The bytes of the test files: byte i has the value (31 * i + 7) mod 256.
std::vector<uint8> Pattern(std::size_t size) {
	std::vector<uint8> bytes(size);
	for (std::size_t index = 0U; index < size; index++) {
		bytes[index] = static_cast<uint8>(index * 31U + 7U);
	}

	return bytes;
}


bool WriteFile(const std::string& path, const std::vector<uint8>& bytes) {
	FILE *file = std::fopen(path.c_str(), "wb");
	if (file == nullptr) {
		return false;
	}

	std::size_t written = std::fwrite(bytes.data(), 1U, bytes.size(), file);
	return std::fclose(file) == 0 && written == bytes.size();
}


// The text of a file, or empty when it cannot be read.
std::string ReadText(const std::string& path) {
	std::string text;
	FILE *file = std::fopen(path.c_str(), "rb");
	if (file == nullptr) {
		return text;
	}

	std::array<char, 256> chunk{};
	std::size_t count = 0U;
	while ((count = std::fread(chunk.data(), 1U, chunk.size(), file)) > 0U) {
		text.append(chunk.data(), count);
	}

	std::fclose(file);
	return text;
}


// True when program is in one of the folders of PATH and can be run. A program that is missing is skipped with its reason.
bool ProgramExists(const char *program) {
	const char *path = std::getenv("PATH");
	if (path == nullptr) {
		return false;
	}

	std::string_view rest(path);
	while (!rest.empty()) {
		std::size_t colon = rest.find(':');
		std::string candidate = std::string(rest.substr(0U, colon)) + "/" + program;
		if (access(candidate.c_str(), X_OK) == 0) {
			return true;
		}

		if (colon == std::string_view::npos) {
			break;
		}

		rest.remove_prefix(colon + 1U);
	}

	return false;
}


// One child process: its id, and its status once it has ended.
struct Child {
	pid_t pid = -1;
	bool exited = false;
	int status = 0;
};


// Starts program with its arguments. Its standard output goes to outputPath, or to /dev/null when outputPath is empty. -1 when the fork fails.
pid_t StartChild(const std::vector<std::string>& arguments, const std::string& outputPath) {
	std::vector<char *> argv;
	std::vector<std::string> copies = arguments;
	for (std::string& argument : copies) {
		argv.push_back(argument.data());
	}

	argv.push_back(nullptr);
	pid_t child = fork();
	if (child == 0) {
		int target = open(outputPath.empty() ? "/dev/null" : outputPath.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
		if (target >= 0) {
			dup2(target, 1);
		}

		execvp(argv[0], argv.data());
		_exit(127);
	}

	return child;
}


// Serves the stack and the HTTP server until every child has ended, or the limit has passed. True when every child ended with status 0. A child
// that is still running at the limit is killed and counts as failed.
bool ServeUntilExit(TapStack& stack, TapServer& server, std::vector<Child>& children) {
	uint32 start = MonotonicMs();
	bool pending = true;
	while (pending && !Expired(start, serveLimitMs)) {
		stack.Poll();
		server.Process();
		pending = false;
		for (Child& child : children) {
			if (child.exited) {
				continue;
			}

			if (waitpid(child.pid, &child.status, WNOHANG) == child.pid) {
				child.exited = true;
			} else {
				pending = true;
			}
		}

		if (pending) {
			Pause();
		}
	}

	bool success = true;
	for (Child& child : children) {
		if (!child.exited) {
			kill(child.pid, SIGKILL);
			static_cast<void>(waitpid(child.pid, &child.status, 0));
			child.exited = true;
			success = false;
		} else if (!WIFEXITED(child.status) || WEXITSTATUS(child.status) != 0) {
			success = false;
		}
	}

	return success;
}


// curl GET of one URL: the body is the file, which must read hello.
void CurlGetsHello(TapStack& stack, TapServer& server, const std::string& directory) {
	std::string output = directory + "/get.txt";
	std::vector<Child> children;
	children.push_back(Child{ StartChild({ "curl", "-s", "-S", "-o", output, std::string(serverUrl) + "/hello" }, "") });
	VHAL_CHECK(children[0].pid > 0);
	VHAL_CHECK(ServeUntilExit(stack, server, children));
	VHAL_CHECK(ReadText(output) == "hello");
}


// curl POST of 1 MB from a file: the server answers with the count and the sum of the bytes it received, and they are the file's.
void CurlPostsOneMegabyte(TapStack& stack, TapServer& server, const std::string& directory) {
	std::vector<uint8> bytes = Pattern(uploadBytes);
	std::string upload = directory + "/upload.bin";
	VHAL_CHECK(WriteFile(upload, bytes));
	std::string reply = directory + "/post.txt";
	std::string expected = "count=" + std::to_string(uploadBytes) + " sum=";
	std::array<char, 9> sumText{};
	std::snprintf(sumText.data(), sumText.size(), "%08x", static_cast<unsigned>(Checksum(bytes)));
	expected += sumText.data();

	std::vector<Child> children;
	children.push_back(Child{ StartChild({ "curl", "-s", "-S", "-o", reply, "--data-binary", "@" + upload, std::string(serverUrl) + "/upload" }, "") });
	VHAL_CHECK(children[0].pid > 0);
	VHAL_CHECK(ServeUntilExit(stack, server, children));
	VHAL_CHECK(ReadText(reply) == expected);
}


// Ten requests in one curl process: curl keeps one connection for them, so the server accepts one connection, and each answer is 200.
void CurlTenRequestsOverOneConnection(TapStack& stack, TapServer& server, const std::string& directory) {
	std::string codes = directory + "/codes.txt";
	std::vector<std::string> arguments = { "curl", "-s", "-S" };
	for (uint32 request = 0U; request < 10U; request++) {
		arguments.push_back("-w");
		arguments.push_back("%{http_code}\n");
		arguments.push_back("-o");
		arguments.push_back("/dev/null");
		arguments.push_back(std::string(serverUrl) + "/hello");
	}

	uint32 acceptedBefore = stack.GetTcpStatistics().connectionsAccepted;
	std::vector<Child> children;
	children.push_back(Child{ StartChild(arguments, codes) });
	VHAL_CHECK(children[0].pid > 0);
	VHAL_CHECK(ServeUntilExit(stack, server, children));
	std::string text = ReadText(codes);
	std::size_t answers = 0U;
	for (std::size_t position = text.find("200\n"); position != std::string::npos; position = text.find("200\n", position + 1U)) {
		answers++;
	}

	VHAL_CHECK_EQ(answers, 10U);
	VHAL_CHECK_EQ(stack.GetTcpStatistics().connectionsAccepted - acceptedBefore, 1U);
}


// Eight curl processes at once, each with its own GET. The server serves them through its four slots, and each reads hello.
void EightCurlsAtOnce(TapStack& stack, TapServer& server, const std::string& directory) {
	std::vector<Child> children;
	std::vector<std::string> outputs;
	for (uint32 index = 0U; index < 8U; index++) {
		std::string output = directory + "/parallel-" + std::to_string(index) + ".txt";
		outputs.push_back(output);
		children.push_back(Child{ StartChild({ "curl", "-s", "-S", "-o", output, std::string(serverUrl) + "/hello" }, "") });
		VHAL_CHECK(children.back().pid > 0);
	}

	VHAL_CHECK(ServeUntilExit(stack, server, children));
	for (const std::string& output : outputs) {
		VHAL_CHECK(ReadText(output) == "hello");
	}
}


// Our HttpClient reads 1 MB from python3 -m http.server, which serves the directory on the kernel's side of the device. The streamed body
// has the file's length and sum, and the status is 200. The server is started first, and the client retries until it listens: a refused
// connection comes back at once, and Python can take seconds to start on a loaded machine, so the time is bounded and not the attempts.
void ClientReadsOneMegabyteFromPython(TapStackRunner& runner, const std::string& directory) {
	std::vector<uint8> bytes = Pattern(uploadBytes);
	VHAL_CHECK(WriteFile(directory + "/big.bin", bytes));
	pid_t python = StartChild({ "python3", "-m", "http.server", std::to_string(pythonPort), "--bind", "10.200.0.1", "--directory", directory }, "");
	VHAL_CHECK(python > 0);
	if (python <= 0) {
		return;
	}

	TapPort port(runner);
	Memory::Heap<> heap(heapBytes);
	Memory::AllocatorOf<Memory::Heap<>> memory(heap);
	HttpClient client(port, memory);
	HttpClient::Request request;
	request.url = pythonUrl;

	ResultStatus sent = ResultStatus::notReady;
	uint32 started = MonotonicMs();
	while (sent != ResultStatus::ok && !Expired(started, TapInteropTest::waitLimitMs)) {
		sent = client.Send(request);
		if (sent != ResultStatus::ok) {
			Pause();
		}
	}

	VHAL_CHECK_EQ(sent, ResultStatus::ok);
	if (sent == ResultStatus::ok) {
		VHAL_CHECK_EQ(client.GetStatusCode(), 200U);
		uint64 count = 0U;
		uint32 sum = fnvOffset;
		ResultStatus read = client.ReadBody([&count, &sum](std::span<const uint8> piece) -> ResultStatus {
			for (uint8 byte : piece) {
				sum = (sum ^ static_cast<uint32>(byte)) * fnvPrime;
			}

			count = count + piece.size();
			return ResultStatus::ok;
		});
		VHAL_CHECK_EQ(read, ResultStatus::ok);
		VHAL_CHECK_EQ(count, static_cast<uint64>(uploadBytes));
		VHAL_CHECK_EQ(sum, Checksum(bytes));
	}

	static_cast<void>(client.Close());
	kill(python, SIGKILL);
	int status = 0;
	static_cast<void>(waitpid(python, &status, 0));
}


// The whole run over an open TAP device: the server on port 8080, then the cases with each program that is installed.
inline void RunInterop(const char *tapName) {
	TapLink link;
	ResultStatus opened = link.Open(tapName);
	VHAL_CHECK_EQ(opened, ResultStatus::ok);
	if (opened != ResultStatus::ok) {
		std::fprintf(stderr, "TestTapHttpInterop: the TAP device %s did not open. Its CI step or the container must make it first.\n", tapName);
		return;
	}

	TapStack stack(link);
	VHAL_CHECK_EQ(stack.SetAddress(ourAddress, netmask24, Ipv4Address()), ResultStatus::ok);
	TapStackRunner runner(stack);
	TapListener listener(runner);
	SocketListenerAdapter::Parameters parameters;
	parameters.port = serverPort;
	parameters.backlog = static_cast<uint8>(backlog);
	VHAL_CHECK_EQ(listener.SetParameters(parameters), ResultStatus::ok);
	TapServer server(listener);
	static_cast<void>(mkdir(workDirectory, 0755));
	const std::string directory = workDirectory;

	if (ProgramExists("curl")) {
		CurlGetsHello(stack, server, directory);
		CurlPostsOneMegabyte(stack, server, directory);
		CurlTenRequestsOverOneConnection(stack, server, directory);
		EightCurlsAtOnce(stack, server, directory);
	} else {
		std::printf("VHAL_SKIP: curl is not on the PATH: the curl cases of TestTapHttpInterop were not run\n");
	}

	if (ProgramExists("python3")) {
		ClientReadsOneMegabyteFromPython(runner, directory);
	} else {
		std::printf("VHAL_SKIP: python3 is not on the PATH: the python case of TestTapHttpInterop was not run\n");
	}

	VHAL_CHECK_EQ(listener.Deinitialization(), ResultStatus::ok);
}


}
#endif


int main() {
#ifdef __linux__
	return TapInteropTest::RunTapProgram("TestTapHttpInterop", &TapHttpInteropTest::RunInterop);
#else
	return TapInteropTest::RunTapProgram("TestTapHttpInterop", nullptr);
#endif
}
