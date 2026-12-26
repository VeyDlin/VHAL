#include <VHAL.h>
#include <VhalCheck.h>
#include "FakeBleAdapter.h"
#include <BleLoopCentral.h>
#include <BleLoopPeripheral.h>

#include <chrono>
#include <cstdio>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>


// The board functions of the check, for the host: the clock of the timeouts, and no free heap.
namespace BleLoopBoard {


uint32 NowMs() {
	return static_cast<uint32>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}


Result<uint32> FreeHeapBytes() {
	return ResultStatus::notSupported;
}


}


// The round of the check on the host: one peripheral and one central, joined by two fakes, with the faults of a scenario injected.
// The verdicts are read from the console output of the round.
namespace {


// The cases in the order of the round.
const std::vector<std::string> caseNames = {
	"scan", "connect", "discover", "read", "write", "writeWithoutResponse", "notify", "indicate", "unsubscribe", "disconnect", "connections",
	"protected value"
};


// The faults of a scenario. Each one is injected on the side that the fake names. Zero or false is no fault.
struct Faults {
	std::size_t dropNotificationAt = 0U;
	std::size_t repeatNotificationAt = 0U;
	std::size_t swapNotificationAt = 0U;
	std::size_t failNotifyCall = 0U;
	bool acceptLongWrite = false;
	bool loseDisconnectedEvent = false;
	uint16 readLimit = 0U;
	bool canEncrypt = true;
	std::size_t duplicateNotifications = 0U;
	std::size_t refuseAttempts = 0U;
	std::size_t silentAttempts = 0U;
	std::size_t dropLinkAtNotification = 0U;
	bool pairOnSubscribe = false;
	bool ignoreEncryptionRule = false;
};


// The console output of a round, written by the central and the peripheral from their threads.
class Capture {
public:
	void Write(const char* text, std::size_t size) {
		std::lock_guard<std::mutex> lock(mutex);
		output.append(text, size);
	}


	std::string Text() {
		std::lock_guard<std::mutex> lock(mutex);
		return output;
	}


private:
	std::mutex mutex;
	std::string output;
};


// The thread that the round runs in. Its stack is not measured on the host.
class TestThread : public OS::IThread {
public:
	void Execute() override {
	}
};


// The waits of a host round are short: a fault ends a wait at its limit, and the round must not take the time of the board.
BleLoop::Timeouts HostLimits() {
	BleLoop::Timeouts limits;
	limits.scanMs = 3000U;
	limits.connectMs = 3000U;
	limits.operationMs = 2000U;
	limits.arrivalMs = 2000U;
	limits.connectGraceMs = 200U;
	limits.settleMs = 10U;
	limits.roundPauseMs = 0U;
	return limits;
}


// Runs rounds with the faults on one central, and returns the console output of all of them.
std::string RunRounds(const Faults& faults, uint32 rounds) {
	// The central's output is the verdict log. The peripheral prints from its own thread, so it has a capture of its own.
	Capture capture;
	Console console;
	console.SetWriteHandler([&capture](const char* text, std::size_t size) {
		capture.Write(text, size);
	});

	Capture peripheralCapture;
	Console peripheralConsole;
	peripheralConsole.SetWriteHandler([&peripheralCapture](const char* text, std::size_t size) {
		peripheralCapture.Write(text, size);
	});

	FakeBleAdapter peripheralRadio;
	FakeBleAdapter centralRadio;
	centralRadio.isCentral = true;
	peripheralRadio.dropNotificationAt = faults.dropNotificationAt;
	peripheralRadio.repeatNotificationAt = faults.repeatNotificationAt;
	peripheralRadio.swapNotificationAt = faults.swapNotificationAt;
	peripheralRadio.failNotifyCall = faults.failNotifyCall;
	peripheralRadio.duplicateNotifications = faults.duplicateNotifications;
	peripheralRadio.dropLinkAtNotification = faults.dropLinkAtNotification;
	centralRadio.refuseAttempts = faults.refuseAttempts;
	centralRadio.silentAttempts = faults.silentAttempts;
	peripheralRadio.acceptLongWrite = faults.acceptLongWrite;
	centralRadio.loseDisconnectedEvent = faults.loseDisconnectedEvent;
	centralRadio.readLimit = faults.readLimit;
	centralRadio.pairOnSubscribe = faults.pairOnSubscribe;
	centralRadio.ignoreEncryptionRule = faults.ignoreEncryptionRule;

	BleLoop::Peripheral peripheral(peripheralRadio, peripheralConsole, faults.canEncrypt);
	BleLoop::Central central(centralRadio, console, HostLimits());
	TestThread serveThread;
	TestThread roundThread;

	// The host task is the last object: its destructor runs the callbacks that are still queued, while the rest is alive.
	FakeHostTask host;
	peripheralRadio.SetPeer(centralRadio, host);

	std::thread serving([&peripheral, &serveThread]() {
		peripheral.Serve(serveThread);
	});

	// The central scans only once the peripheral advertises, so the round starts after that.
	std::chrono::steady_clock::time_point until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
	while (!peripheralRadio.advertising.load() && std::chrono::steady_clock::now() < until) {
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}

	central.Start();
	for (uint32 round = 1U; round <= rounds; round++) {
		central.RunRound(roundThread, round);
	}

	peripheral.Stop();
	serving.join();
	return capture.Text();
}


// Runs one round with the faults, and returns its console output.
std::string RunRound(const Faults& faults) {
	return RunRounds(faults, 1U);
}


// The lines of a text that begin with the prefix.
std::vector<std::string> LinesWith(const std::string& text, const std::string& prefix) {
	std::vector<std::string> found;
	std::size_t start = 0U;
	while (start < text.size()) {
		std::size_t end = text.find('\n', start);
		if (end == std::string::npos) {
			end = text.size();
		}

		std::string line = text.substr(start, end - start);
		if (!line.empty() && line.back() == '\r') {
			line.pop_back();
		}

		if (line.compare(0U, prefix.size(), prefix) == 0) {
			found.push_back(line);
		}

		start = end + 1U;
	}

	return found;
}


// True when the line is the verdict of the case: the word, then the end of the line or a colon and the detail.
bool IsVerdictOf(const std::string& line, const std::string& verdict, const std::string& name) {
	const std::string start = verdict + " " + name;
	if (line.compare(0U, start.size(), start) != 0) {
		return false;
	}

	return line.size() == start.size() || line[start.size()] == ':';
}


// True when every case passed, in the order of the round, and the round says so.
bool AllPassed(const std::string& text) {
	std::vector<std::string> verdicts = LinesWith(text, "PASS ");
	std::vector<std::string> failures = LinesWith(text, "FAIL ");
	if (!failures.empty() || verdicts.size() != caseNames.size()) {
		return false;
	}

	for (std::size_t index = 0U; index < caseNames.size(); index++) {
		if (!IsVerdictOf(verdicts[index], "PASS", caseNames[index])) {
			return false;
		}
	}

	return LinesWith(text, "RESULT 12 passed, 0 failed, 0 skipped, 0 links lost").size() == 1U;
}


// True when exactly the named case failed, with a reason that contains the text, and the other cases passed.
bool ExactlyOneFailure(const std::string& text, const std::string& failedCase, const std::string& reason, uint32 linksLost = 0U) {
	std::vector<std::string> failures = LinesWith(text, "FAIL ");
	if (failures.size() != 1U) {
		return false;
	}

	const std::string expectedStart = "FAIL " + failedCase + ": ";
	if (failures[0].compare(0U, expectedStart.size(), expectedStart) != 0 || failures[0].find(reason) == std::string::npos) {
		return false;
	}

	std::vector<std::string> verdicts = LinesWith(text, "PASS ");
	if (verdicts.size() != caseNames.size() - 1U) {
		return false;
	}

	return LinesWith(text, "RESULT 11 passed, 1 failed, 0 skipped, " + std::to_string(linksLost) + " links lost").size() == 1U;
}


// Prints the output of a round that did not give the expected verdicts, so that the reason shows in the test log.
void PrintOnMismatch(const char* name, const std::string& text) {
	std::fprintf(stderr, "--- output of %s ---\n%s--- end ---\n", name, text.c_str());
}


void TestNormalRoundPasses() {
	std::string text = RunRound(Faults{});
	bool passed = AllPassed(text);
	if (!passed) {
		PrintOnMismatch("the normal round", text);
	}

	VHAL_CHECK(passed);
}


// Protected value, three outcomes that pass and one that must fail. The normal round is the first outcome: the subscription is refused
// over the open link and no value arrives. The peripheral's status reports whether it can encrypt, and the case is skipped without it.

// Each value arrives three times while the check runs. The check reads the values it stored when it starts. Which of two reasons it gives
// depends on the timing of the arrivals: the first problem of the stored values, the repeat of 0 at the second arrival, or the overflow when
// the arrays were full at the start. Both fail the case, and neither reads past the arrays.
void TestArrivalsWhileTheCheckRunsFailNotify() {
	Faults faults;
	faults.duplicateNotifications = 2U;
	std::string text = RunRound(faults);
	bool caught = ExactlyOneFailure(text, "notify", "repeated 0 at arrival 1") || ExactlyOneFailure(text, "notify", "more than 256 values arrived");
	if (!caught) {
		PrintOnMismatch("arrivals past the store", text);
	}

	VHAL_CHECK(caught);
}


// The stack ends an attempt with ConnectFailed once: the case says so, and the round goes on.
void TestAttemptFailedOnceIsRepeated() {
	Faults faults;
	faults.refuseAttempts = 1U;
	std::string text = RunRound(faults);
	bool passed = AllPassed(text) && LinesWith(text, "  connection attempt repeated 1 times").size() == 1U
		&& LinesWith(text, "TOTAL rounds 1, rounds without FAIL 1, connections made 14, attempts repeated 1, links lost 0").size() == 1U;
	if (!passed) {
		PrintOnMismatch("an attempt failed once", text);
	}

	VHAL_CHECK(passed);
}


// Three attempts in a row that fail: only the third is a FAIL of the connect case. The next case connects and discovers again.
void TestAttemptFailedThreeTimesFailsConnect() {
	Faults faults;
	faults.refuseAttempts = 3U;
	std::string text = RunRound(faults);
	bool caught = ExactlyOneFailure(text, "connect", "the connection attempt failed 3 times in a row")
		&& LinesWith(text, "  connection attempt repeated 2 times").size() == 1U;
	if (!caught) {
		PrintOnMismatch("an attempt failed three times", text);
	}

	VHAL_CHECK(caught);
}


// An attempt that gets no event within its limit fails the connect case at once, with its own words.
void TestSilentAttemptFailsConnectAtOnce() {
	Faults faults;
	faults.silentAttempts = 1U;
	std::string text = RunRound(faults);
	bool caught = ExactlyOneFailure(text, "connect", "no connect event within");
	if (!caught) {
		PrintOnMismatch("a silent attempt", text);
	}

	VHAL_CHECK(caught);
}


// The link ends in the middle of the notifications: the notify case says it was lost after two steps, and the indicate case connects and
// discovers again, so the round has one failure and one link lost.
void TestLinkLostInNotificationsCostsOneFail() {
	Faults faults;
	faults.dropLinkAtNotification = 50U;
	std::string text = RunRound(faults);
	bool caught = ExactlyOneFailure(text, "notify", "link lost after 2 steps", 1U)
		&& LinesWith(text, "TOTAL rounds 1, rounds without FAIL 0, connections made 15, attempts repeated 0, links lost 1").size() == 1U;
	if (!caught) {
		PrintOnMismatch("a link lost in the notifications", text);
	}

	VHAL_CHECK(caught);
}


void TestProtectedRefusedWithoutValue() {
	std::string text = RunRound(Faults{});
	bool named = LinesWith(text, "PASS protected value: subscription refused with status 1, no value arrived").size() == 1U;
	if (!named) {
		PrintOnMismatch("the refused subscription", text);
	}

	VHAL_CHECK(named);
}


void TestProtectedPairedThenValuesInOrder() {
	Faults faults;
	faults.pairOnSubscribe = true;
	std::string text = RunRound(faults);
	bool passed = AllPassed(text) && LinesWith(text, "PASS protected value: paired by the stack, 5 values in order").size() == 1U;
	if (!passed) {
		PrintOnMismatch("the paired subscription", text);
	}

	VHAL_CHECK(passed);
}


// The port that accepts the subscription over the open link: the values arrive over a link that was never encrypted, and the case fails.
void TestProtectedOpenLinkFails() {
	Faults faults;
	faults.ignoreEncryptionRule = true;
	std::string text = RunRound(faults);
	bool caught = ExactlyOneFailure(text, "protected value", "5 values arrived over a link that was never encrypted");
	if (!caught) {
		PrintOnMismatch("a subscription over an open link", text);
	}

	VHAL_CHECK(caught);
}


// The skipped count starts from zero in every round: two rounds that each skip the case say one skip each.
void TestSkippedCountStartsEachRound() {
	Faults faults;
	faults.canEncrypt = false;
	std::string text = RunRounds(faults, 2U);
	bool counted = LinesWith(text, "RESULT 11 passed, 0 failed, 1 skipped, 0 links lost").size() == 2U
		&& LinesWith(text, "TOTAL rounds 2, rounds without FAIL 2,").size() == 1U;
	if (!counted) {
		PrintOnMismatch("two skipping rounds", text);
	}

	VHAL_CHECK(counted);
}


void TestProtectedSkippedWithoutEncryption() {
	Faults faults;
	faults.canEncrypt = false;
	std::string text = RunRound(faults);
	bool skipped = LinesWith(text, "SKIP protected value: the peripheral cannot encrypt").size() == 1U
		&& LinesWith(text, "RESULT 11 passed, 0 failed, 1 skipped, 0 links lost").size() == 1U
		&& LinesWith(text, "FAIL ").empty();
	if (!skipped) {
		PrintOnMismatch("the skipped protected value", text);
	}

	VHAL_CHECK(skipped);
}


// Each fault below must be caught by exactly the case it breaks, with the reason that names the number.

void TestDroppedNotificationFailsNotify() {
	Faults faults;
	faults.dropNotificationAt = 58U;
	std::string text = RunRound(faults);
	bool caught = ExactlyOneFailure(text, "notify", "lost number 57");
	if (!caught) {
		PrintOnMismatch("a dropped notification", text);
	}

	VHAL_CHECK(caught);
}


void TestRepeatedNotificationFailsNotify() {
	Faults faults;
	faults.repeatNotificationAt = 33U;
	std::string text = RunRound(faults);
	bool caught = ExactlyOneFailure(text, "notify", "repeated 32 at arrival 33");
	if (!caught) {
		PrintOnMismatch("a repeated notification", text);
	}

	VHAL_CHECK(caught);
}


void TestSwappedNotificationsFailNotify() {
	Faults faults;
	faults.swapNotificationAt = 10U;
	std::string text = RunRound(faults);
	bool caught = ExactlyOneFailure(text, "notify", "out of order: number 9 arrived after 10 (arrival 9)");
	if (!caught) {
		PrintOnMismatch("swapped notifications", text);
	}

	VHAL_CHECK(caught);
}


void TestAcceptedLongWriteFailsWrite() {
	Faults faults;
	faults.acceptLongWrite = true;
	std::string text = RunRound(faults);
	bool caught = ExactlyOneFailure(text, "write", "a write of 8 bytes into a 4-byte value was accepted");
	if (!caught) {
		PrintOnMismatch("an accepted long write", text);
	}

	VHAL_CHECK(caught);
}


void TestLostDisconnectedEventFailsDisconnect() {
	Faults faults;
	faults.loseDisconnectedEvent = true;
	std::string text = RunRound(faults);
	bool caught = ExactlyOneFailure(text, "disconnect", "no Disconnected event");
	if (!caught) {
		PrintOnMismatch("a lost Disconnected event", text);
	}

	VHAL_CHECK(caught);
}


// A read that returns only the first MTU-1 bytes, which is what a single read request does: the case must say how many bytes came.
void TestTruncatedReadFailsRead() {
	Faults faults;
	faults.readLimit = 22U;
	std::string text = RunRound(faults);
	bool caught = ExactlyOneFailure(text, "read", "the 200-byte value came back with 22 bytes");
	if (!caught) {
		PrintOnMismatch("a truncated read", text);
	}

	VHAL_CHECK(caught);
}


// A send that the stack refuses with busy is repeated, and it is not a loss: the round passes.
void TestRefusedSendIsRepeatedNotLost() {
	Faults faults;
	faults.failNotifyCall = 5U;
	std::string text = RunRound(faults);
	bool passed = AllPassed(text);
	if (!passed) {
		PrintOnMismatch("a refused send", text);
	}

	VHAL_CHECK(passed);
}


}


int main() {
	TestNormalRoundPasses();
	TestDroppedNotificationFailsNotify();
	TestRepeatedNotificationFailsNotify();
	TestSwappedNotificationsFailNotify();
	TestAcceptedLongWriteFailsWrite();
	TestLostDisconnectedEventFailsDisconnect();
	TestTruncatedReadFailsRead();
	TestRefusedSendIsRepeatedNotLost();
	TestArrivalsWhileTheCheckRunsFailNotify();
	TestAttemptFailedOnceIsRepeated();
	TestAttemptFailedThreeTimesFailsConnect();
	TestSilentAttemptFailsConnectAtOnce();
	TestLinkLostInNotificationsCostsOneFail();
	TestProtectedRefusedWithoutValue();
	TestProtectedPairedThenValuesInOrder();
	TestProtectedOpenLinkFails();
	TestProtectedSkippedWithoutEncryption();
	TestSkippedCountStartsEachRound();

	return VhalCheck::Finish("TestBleLoop");
}
