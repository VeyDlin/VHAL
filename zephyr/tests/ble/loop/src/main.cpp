#include <Bsp.h>
#include <VHAL.h>
#include <BleLoopBoard.h>
#include <BleLoopCentral.h>
#include <BleLoopPeripheral.h>
#include <zephyr/kernel.h>
#include <new>

extern "C" {
#include "babblekit/testcase.h"
#include "babblekit/sync.h"
}


// The BLE loop check over two simulated devices, each with one VHAL adapter: the peripheral (device 0) and the central (device 1) of
// .demo/Shared/BleLoop. The central runs two rounds and checks the counts of each; then it sends the sync. The peripheral waits for the
// sync, and checks the counts it made. Each device returns from its test main with its result.
namespace {


#ifdef CONFIG_BT_SMP
// The port encrypts a link once the peer has paired. Without the security manager the port refuses an encrypted characteristic.
constexpr bool canEncrypt = true;
#else
constexpr bool canEncrypt = false;
#endif

constexpr uint32 roundCount = 2U;

// The cases of a round that pass, and the cases skipped without the security manager.
constexpr uint32 passedPerRound = canEncrypt ? 12U : 11U;
constexpr uint32 skippedPerRound = canEncrypt ? 0U : 1U;

// The limit of the wait for the central's sync, and of the wait for the last disconnect after it.
constexpr uint32 syncWaitMs = 600000U;
constexpr uint32 disconnectWaitMs = 10000U;

K_SEM_DEFINE(syncSem, 0, 1);
K_THREAD_STACK_DEFINE(syncStack, 2048);
k_thread syncThread;


void WaitForCentral(void *first, void *second, void *third) {
	ARG_UNUSED(first);
	ARG_UNUSED(second);
	ARG_UNUSED(third);
	bk_sync_wait();
	k_sem_give(&syncSem);
}


// The objects of the run live until the device ends, in storage that is never destroyed: a destructor would run at the exit of the device
// while the radio still runs.
ABle& TheAdapter() {
	alignas(ABle) static uint8 storage[sizeof(ABle)];
	static ABle* adapter = new (storage) ABle();
	return *adapter;
}


BleLoop::Peripheral& ThePeripheral() {
	alignas(BleLoop::Peripheral) static uint8 storage[sizeof(BleLoop::Peripheral)];
	static BleLoop::Peripheral* peripheral = new (storage) BleLoop::Peripheral(TheAdapter(), System::console, canEncrypt);
	return *peripheral;
}


BleLoop::Central& TheCentral() {
	alignas(BleLoop::Central) static uint8 storage[sizeof(BleLoop::Central)];
	static BleLoop::Central* central = new (storage) BleLoop::Central(TheAdapter(), System::console, BleLoop::Timeouts());
	return *central;
}


class PeripheralThread : public OS::ThreadStatic<OS::StackWords(4096)> {
public:
	void Execute() override {
		ThePeripheral().Serve(*this);
		TEST_FAIL("loop peripheral: the service stopped");
	}
};


class CentralThread : public OS::ThreadStatic<OS::StackWords(8192)> {
public:
	void Execute() override {
		ResultStatus started = TheCentral().Start();
		if (started != ResultStatus::ok) {
			TEST_FAIL("loop central: the radio did not start, status %u", static_cast<unsigned int>(started));
		}

		for (uint32 round = 1U; round <= roundCount; round++) {
			TheCentral().RunRound(*this, round);
			BleLoop::Central::RoundCounts counts = TheCentral().LastRound();
			if (counts.passed != passedPerRound || counts.failed != 0U || counts.skipped != skippedPerRound) {
				TEST_FAIL("loop central: round %u has %u passed, %u failed, %u skipped",
					static_cast<unsigned int>(round),
					static_cast<unsigned int>(counts.passed),
					static_cast<unsigned int>(counts.failed),
					static_cast<unsigned int>(counts.skipped));
			}
		}

		bk_sync_send();
		TEST_PASS_AND_EXIT("loop central: %u rounds as expected", static_cast<unsigned int>(roundCount));
	}
};


PeripheralThread peripheralThread;
CentralThread centralThread;


}


namespace BleLoopBoard {


uint32 NowMs() {
	return System::GetTick32();
}


Result<uint32> FreeHeapBytes() {
	return ResultStatus::notSupported;
}


}


// The peripheral: serves until the central has reported, then checks the counts of its connections and of its writes.
void PeripheralMain(void) {
	TEST_START("loop peripheral");
	Bsp::Init();
	if (bk_sync_init() != 0) {
		TEST_FAIL("loop peripheral: the sync channel did not open");
	}

	k_thread_create(&syncThread, syncStack, K_THREAD_STACK_SIZEOF(syncStack), WaitForCentral, NULL, NULL, NULL, 7, 0, K_NO_WAIT);
	OS::Rtos::CreateThread(peripheralThread, OS::ThreadPriority::normal, "peripheral");

	if (k_sem_take(&syncSem, K_MSEC(syncWaitMs)) != 0) {
		TEST_FAIL("loop peripheral: the central did not report within %u ms", static_cast<unsigned int>(syncWaitMs));
	}

	// The central's last disconnect may be reported after its sync, so the counts are read once every link has ended.
	BleLoop::Status counts = ThePeripheral().Counts();
	for (uint32 waited = 0U; counts.connections != counts.disconnections && waited < disconnectWaitMs; waited += 10U) {
		k_sleep(K_MSEC(10));
		counts = ThePeripheral().Counts();
	}

	if (counts.connections == 0U || counts.connections != counts.disconnections) {
		TEST_FAIL("loop peripheral: %u connections and %u disconnections", static_cast<unsigned int>(counts.connections),
			static_cast<unsigned int>(counts.disconnections));
	}

	if (counts.fastWrites != roundCount * BleLoop::fastWriteCount || counts.fastWritesCorrupt != 0U || counts.fastWritesOutOfOrder != 0U) {
		TEST_FAIL("loop peripheral: %u writes without response, %u corrupt, %u out of order",
			static_cast<unsigned int>(counts.fastWrites), static_cast<unsigned int>(counts.fastWritesCorrupt),
			static_cast<unsigned int>(counts.fastWritesOutOfOrder));
	}

	if (counts.rejectedCommands != 0U || counts.protectedPresent != (canEncrypt ? 1U : 0U)) {
		TEST_FAIL("loop peripheral: %u commands rejected, protected value flag %u", static_cast<unsigned int>(counts.rejectedCommands),
			static_cast<unsigned int>(counts.protectedPresent));
	}

	TEST_PASS_AND_EXIT("loop peripheral: %u connections, %u writes without response",
		static_cast<unsigned int>(counts.connections), static_cast<unsigned int>(counts.fastWrites));
}


// The central: runs the rounds on its own thread, and waits for it to end.
void CentralMain(void) {
	TEST_START("loop central");
	Bsp::Init();
	if (bk_sync_init() != 0) {
		TEST_FAIL("loop central: the sync channel did not open");
	}

	OS::Rtos::CreateThread(centralThread, OS::ThreadPriority::normal, "central");
	while (true) {
		k_sleep(K_SECONDS(10));
	}
}


const bst_test_instance testPeripheral[] = {
	{
		.test_id = const_cast<char *>("peripheral"),
		.test_main_f = PeripheralMain,
	},
	BSTEST_END_MARKER,
};


const bst_test_instance testCentral[] = {
	{
		.test_id = const_cast<char *>("central"),
		.test_main_f = CentralMain,
	},
	BSTEST_END_MARKER,
};


extern "C" {
struct bst_test_list *InstallLoop(struct bst_test_list *tests) {
	tests = bst_add_tests(tests, testPeripheral);
	return bst_add_tests(tests, testCentral);
}

bst_test_install_t test_installers[] = {
	InstallLoop,
	nullptr,
};

int main(void) {
	bst_main();
	return 0;
}
}
