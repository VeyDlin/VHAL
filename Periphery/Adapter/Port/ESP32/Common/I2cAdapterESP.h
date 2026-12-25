#pragma once
#include <Adapter/I2cAdapter.h>
#include <Utilities/Data/ByteConverter.h>
#include "sdkconfig.h"
#include "soc/soc_caps.h"
// task.h refuses to compile unless FreeRTOS.h comes first (freertos/task.h:38). The asynchronous master needs the task API in every build.
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"


// Slave mode needs the version 2 driver and a chip that reads the stretch cause. The driver then stretches SCL until the adapter clears
// it, and reports each address match before the transfer (i2c_slave_v2.c:118-137). Without either, slave mode is notSupported.
#if CONFIG_I2C_ENABLE_SLAVE_DRIVER_VERSION_2 && SOC_I2C_SLAVE_CAN_GET_STRETCH_CAUSE
#define VHAL_ESP_I2C_SLAVE_ENABLED 1
#include "driver/i2c_slave.h"
#include "hal/i2c_ll.h"
#else
#define VHAL_ESP_I2C_SLAVE_ENABLED 0
#endif


using AI2c = class I2cAdapterESP;


class I2cAdapterESP : public I2cAdapter<void> {
protected:
	i2c_master_bus_handle_t busHandle = nullptr;

	static constexpr uint8 maxDevices = 128;
	i2c_master_dev_handle_t devHandles[maxDevices] = {};

	i2c_port_num_t port = I2C_NUM_0;
	int sdaPin = -1;
	int sclPin = -1;


private:
	// The request of the asynchronous transfer that the worker runs. The buffer stays the caller's until the completion.
	struct AsyncRequest {
		i2c_master_dev_handle_t handle = nullptr;
		uint16 address = 0;
		uint8 addressSize = 0;
		bool isRead = false;
		uint8 *data = nullptr;
		uint32 size = 0;
	};

	// The worker task of the asynchronous master. It is created by the first asynchronous call, so a user of the blocking master gets no task
	// and no RAM for it, and it ends when the stop is set and it is woken. The request and the stop are read and written under
	// System::CriticalSection, since a start and the worker run on two tasks.
	static constexpr uint32 asyncTaskStackSize = 4096U;
	static constexpr UBaseType_t asyncTaskPriority = 10U;
	static constexpr uint32 workerExitMarginMs = 100U;

	TaskHandle_t workerHandle = nullptr;
	AsyncRequest pendingRequest;
	volatile bool requestPending = false;
	volatile bool workerStopping = false;
	volatile bool workerExited = false;

#if VHAL_ESP_I2C_SLAVE_ENABLED
	// The FIFO length the adapter fills on a read, and the largest write a hold keeps (deferredCapacity).
	static constexpr uint8 fifoLength = SOC_I2C_FIFO_LEN;
	static constexpr uint32 deferredCapacity = 64U;

	// The depth of the driver's receive ring and receive buffer (i2c_slave_v2.c:274-285). A write longer than this loses its tail, because
	// the driver drops a byte that does not fit the ring without a report (i2c_slave_v2.c:102-105).
	static constexpr uint32 receiveBufferDepth = 256U;

	// The slave device of the driver. Only the thread changes it, and the interrupt does not read it.
	i2c_slave_dev_handle_t slaveHandle = nullptr;

	// The state shared by the interrupt and the thread. The flags and the counts are read and written under System::CriticalSection, which is
	// the port's spinlock and is valid in an interrupt (see ServeRead). A decision is taken under the lock, and the callbacks and the FIFO
	// fill run after it, outside the lock.
	//
	// The held bytes are the exception: deferredBytes and deferredLength are not locked on each access. The interrupt copies the bytes and the
	// length, and only then sets writeDeferred under the lock. The thread reads them only after it sees writeDeferred under the lock, and it
	// clears writeDeferred before it reads them again. While writeDeferred is set, the interrupt drops a second write (HandleReceive), so
	// nothing writes the bytes during the hand-off.
	volatile bool slaveListening = false;

	// The claims on the transfer. An interrupt that serves an event sets interruptInEvent for the length of the event. ReleaseSlave waits for
	// it to clear, then sets threadReplaying for the length of its replay. Each context clears only its own flag.
	volatile bool interruptInEvent = false;
	volatile bool threadReplaying = false;

	// The task that runs the replay that threadReplaying claims. A stop from another task waits for that replay (StopSlaveListen).
	volatile TaskHandle_t replayOwner = nullptr;

	volatile bool inAddressMatch = false;
	volatile bool holdRequested = false;
	volatile bool readStretched = false;
	volatile bool readPendingEnd = false;
	volatile bool writeDeferred = false;
	volatile bool writeDeferredStop = false;
	volatile uint32 deferredLength = 0;
	volatile uint8 deferredBytes[deferredCapacity] = {};
#endif


public:
	I2cAdapterESP() = default;

	I2cAdapterESP(i2c_port_num_t i2cPort, int sda, int scl)
		: port(i2cPort), sdaPin(sda), sclPin(scl) { }

	~I2cAdapterESP() {
		if (peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}


	// Refused with busy while the slave listens, or while a held read or write or a replay is pending. The caller stops the listen
	// first, since a change of the parameters would otherwise stop a listen it did not stop.
	ResultStatus SetParameters(Parameters val) override {
#if VHAL_ESP_I2C_SLAVE_ENABLED
		if (SlaveBusy()) {
			return ResultStatus::busy;
		}
#endif
		return I2cAdapter<void>::SetParameters(val);
	}


	void IrqEventHandler() override { }
	void IrqErrorHandler() override { }


	// Removes the devices this adapter attached, then deletes the bus it created. The devices go first, because
	// i2c_del_master_bus() refuses a bus that still has devices (esp_driver_i2c/i2c_master.c). The bus is released only because
	// this adapter created it: busHandle is set only when i2c_new_master_bus() succeeded here. A failed call returns error with
	// the handles it has not released kept, so a second call finishes the work.
	ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		status = ReleaseHandles();
		if (status != ResultStatus::ok) {
			return status;
		}

		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}


	ResultStatus CheckDevice(uint8 address, uint16 repeat = 1) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}
		if (busHandle == nullptr) {
			return ResultStatus::noInit;
		}

		for (uint16 i = 0; i < repeat; i++) {
			if (i2c_master_probe(busHandle, address, timeout) != ESP_OK) {
				return ResultStatus::error;
			}
		}
		return ResultStatus::ok;
	}


	ResultStatus CheckDeviceAsync(uint8, uint16 = 1) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}
		return ResultStatus::notSupported;
	}


	Result<uint8> Scan(uint8 *listBuffer, uint8 size) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}
		if (busHandle == nullptr) {
			return ResultStatus::noInit;
		}

		uint8 count = 0;

		for (uint8 addr = 1; addr < 128 && count < size; addr++) {
			if (i2c_master_probe(busHandle, addr, 50) == ESP_OK) {
				listBuffer[count++] = addr;
			}
		}

		return count;
	}


	Result<uint8> ScanAsync(uint8 *, uint8) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}
		return ResultStatus::notSupported;
	}


	// The blocking master calls. They return busy while an asynchronous transfer runs (state is busy), so the bus is never used by two transfers.
	ResultStatus WriteByteArray(uint8 device, uint16 address, uint8 addressSize, uint8* writeData, uint32 dataSize) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}
		if (busHandle == nullptr) {
			return ResultStatus::noInit;
		}
		// A fast refusal, outside a critical section. It is not the guard: the IDF bus lock (i2c_master.c:990) serialises a blocking transfer
		// with a worker transfer, so the two never run at once, and a blocking call that has to wait for the bus times out there.
		if (ReadState() == ResultStatus::busy) {
			return ResultStatus::busy;
		}

		i2c_master_dev_handle_t handle;
		auto status = EnsureDeviceHandle(device, handle);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (Transmit(handle, address, addressSize, writeData, dataSize) != ESP_OK) {
			return ResultStatus::error;
		}
		return ResultStatus::ok;
	}


	ResultStatus ReadByteArray(uint8 device, uint16 address, uint8 addressSize, uint8* readData, uint32 dataSize) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}
		if (busHandle == nullptr) {
			return ResultStatus::noInit;
		}
		// A fast refusal, outside a critical section. It is not the guard: the IDF bus lock (i2c_master.c:990) serialises a blocking transfer
		// with a worker transfer, so the two never run at once, and a blocking call that has to wait for the bus times out there.
		if (ReadState() == ResultStatus::busy) {
			return ResultStatus::busy;
		}

		i2c_master_dev_handle_t handle;
		auto status = EnsureDeviceHandle(device, handle);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (Receive(handle, address, addressSize, readData, dataSize) != ESP_OK) {
			return ResultStatus::error;
		}
		return ResultStatus::ok;
	}


	// The asynchronous master runs the blocking transfer on a worker task, since a blocking transfer waits for the bus and cannot run in an
	// interrupt. The task is created by the first call, and the completion (onComplete, or onError with the Error of the result) runs on it,
	// not in an interrupt, as the UART port's callbacks do. The buffers stay
	// the caller's until the completion.
	ResultStatus WriteByteArrayAsync(uint8 device, uint16 address, uint8 addressSize, uint8 *writeData, uint32 dataSize) override {
		return StartAsync(device, address, addressSize, writeData, dataSize, false);
	}


	ResultStatus ReadByteArrayAsync(uint8 device, uint16 address, uint8 addressSize, uint8 *readData, uint32 dataSize) override {
		return StartAsync(device, address, addressSize, readData, dataSize, true);
	}


	// The wait of the base class, with the state read as the worker writes it (ReadState).
	ResultStatus Await() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return AwaitState([this]() -> ResultStatus {
			return ReadState();
		});
	}


	// The port holds the bus after an address match: a read waits for ReleaseSlave, and a write is copied and delivered then.
	bool SupportsSlaveHold() const override {
#if VHAL_ESP_I2C_SLAVE_ENABLED
		return true;
#else
		return false;
#endif
	}


	// Valid only inside onSlaveAddressMatch, where inAddressMatch is set. A read is then not filled until ReleaseSlave, and a write is copied
	// and delivered at ReleaseSlave. Outside the callback it returns busy.
	ResultStatus HoldSlave() override {
#if VHAL_ESP_I2C_SLAVE_ENABLED
		System::CriticalSection(true);
		bool inside = inAddressMatch;
		if (inside) {
			holdRequested = true;
		}
		System::CriticalSection(false);

		return inside ? ResultStatus::ok : ResultStatus::busy;
#else
		return ResultStatus::notSupported;
#endif
	}


	// Called from a thread, and refused from an interrupt, where it would wait for its own event. It first waits for an event the interrupt
	// is serving, so the decision sees that event's result, then takes the hold under the lock and replays it. Outside a hold it returns ok
	// and does nothing.
	ResultStatus ReleaseSlave() override {
#if VHAL_ESP_I2C_SLAVE_ENABLED
		if (System::IsInterrupt()) {
			return ResultStatus::busy;
		}

		bool hasHold = false;
		bool waiting = true;
		while (waiting) {
			System::CriticalSection(true);
			waiting = interruptInEvent;
			if (!waiting) {
				// A replay starts only while the listen is on, checked here under the lock: a stop that has ended the listen leaves nothing to replay.
				hasHold = slaveListening && !threadReplaying && (writeDeferred || readStretched);
				if (hasHold) {
					threadReplaying = true;
					replayOwner = xTaskGetCurrentTaskHandle();
				}
			}
			System::CriticalSection(false);
		}

		if (hasHold) {
			ReplayHold();
		}
		return ResultStatus::ok;
#else
		return ResultStatus::notSupported;
#endif
	}


protected:
	ResultStatus Initialization() override {
		auto status = BeforeInitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		if (parameters.mode == Mode::Slave) {
			return InitializationSlave();
		}

		status = ReleaseHandles();
		if (status != ResultStatus::ok) {
			return status;
		}
		ResetAsyncState();

		if (RecoverBus() != ResultStatus::ok) {
			return ResultStatus::error;
		}

		i2c_master_bus_config_t bus_config = {};
		bus_config.i2c_port = port;
		bus_config.sda_io_num = static_cast<gpio_num_t>(sdaPin);
		bus_config.scl_io_num = static_cast<gpio_num_t>(sclPin);
		bus_config.clk_source = I2C_CLK_SRC_DEFAULT;
		bus_config.glitch_ignore_cnt = 7;
		if (parameters.digitalFilter != 0) {
			bus_config.glitch_ignore_cnt = parameters.digitalFilter;
		}
		bus_config.flags.enable_internal_pullup = !parameters.analogFilter;

		if (i2c_new_master_bus(&bus_config, &busHandle) != ESP_OK) {
			return ResultStatus::error;
		}

		return AfterInitialization();
	}


	// Creates the slave device on first use, registers the interrupt callbacks, and turns the listen on. The device is kept between listens:
	// a stop from inside an event can not delete it, so the next call from a thread does.
	ResultStatus StartSlaveListen() override {
#if VHAL_ESP_I2C_SLAVE_ENABLED
		if (peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}
		if (parameters.mode != Mode::Slave) {
			return ResultStatus::notSupported;
		}

		if (slaveHandle == nullptr) {
			i2c_slave_config_t config = {};
			config.i2c_port = port;
			config.sda_io_num = static_cast<gpio_num_t>(sdaPin);
			config.scl_io_num = static_cast<gpio_num_t>(sclPin);
			config.clk_source = I2C_CLK_SRC_DEFAULT;
			// The adapter fills the TX FIFO itself and never writes the send ring, so the ring only needs a depth: one FIFO length.
			config.send_buf_depth = SOC_I2C_FIFO_LEN;
			config.receive_buf_depth = receiveBufferDepth;
			config.slave_addr = parameters.slaveAddress;
			config.addr_bit_len = (parameters.addressingMode == AddressingMode::B10) ? I2C_ADDR_BIT_LEN_10 : I2C_ADDR_BIT_LEN_7;
			// Zero selects the driver's default interrupt level (i2c_slave_v2.c:297-298), which a thread's critical section masks (rv_utils.h:71).
			config.intr_priority = 0;
			config.flags.enable_internal_pullup = !parameters.analogFilter;

			if (i2c_new_slave_device(&config, &slaveHandle) != ESP_OK) {
				return ResultStatus::error;
			}

			i2c_slave_event_callbacks_t callbacks = {};
			callbacks.on_request = OnSlaveRequest;
			callbacks.on_receive = OnSlaveReceive;
			if (i2c_slave_register_event_callbacks(slaveHandle, &callbacks, this) != ESP_OK) {
				i2c_del_slave_device(slaveHandle);
				slaveHandle = nullptr;
				return ResultStatus::error;
			}
		}

		System::CriticalSection(true);
		slaveListening = true;
		System::CriticalSection(false);
		return ResultStatus::ok;
#else
		return ResultStatus::notSupported;
#endif
	}


	// Ends the listen. From a thread, it first waits for an event the interrupt is serving, and for a replay another task runs, so the release
	// below does not race them. A pending read end is reported before it returns, once. A held write is discarded with no Stop and no
	// EndTransfer, since a stop is not an error and the transfer's end is not reported after it. A read held by the stretch is
	// released: the TX FIFO is reset and the stretch cleared, so the master reads filler. Inside an event or a replay of this task the device
	// is kept (see StartSlaveListen).
	ResultStatus StopSlaveListen() override {
#if VHAL_ESP_I2C_SLAVE_ENABLED
		if (slaveHandle == nullptr) {
			return ResultStatus::ok;
		}

		// The wait and the decision are one step. Under the lock, the stop checks for an interrupt event in flight, and for a replay that another
		// task owns. If there is one, it releases the lock, sleeps and checks again. If there is none, it clears the listen and takes the
		// decision in the same critical section, so no event and no replay can start between the check and the decision. An
		// interrupt never waits. The caller of a replay is its own task, so the replay's own callbacks stop without waiting.
		const bool fromInterrupt = System::IsInterrupt();
		const TaskHandle_t caller = xTaskGetCurrentTaskHandle();
		bool pendingEnd = false;
		bool releasedRead = false;
		bool insideEvent = false;
		bool waiting = true;
		while (waiting) {
			System::CriticalSection(true);
			waiting = !fromInterrupt && (interruptInEvent || (threadReplaying && replayOwner != caller));
			if (!waiting) {
				slaveListening = false;
				pendingEnd = readPendingEnd;
				readPendingEnd = false;
				writeDeferred = false;
				releasedRead = readStretched;
				readStretched = false;
				insideEvent = interruptInEvent || threadReplaying;
			}
			System::CriticalSection(false);

			if (waiting) {
				System::DelayMs(1);
			}
		}

		// The pending read end is reported after the decision, once: the listen is off, so no later event reports it again.
		if (pendingEnd) {
			CallSlaveStop(true);
			CallSlaveEndTransfer();
		}
		if (releasedRead) {
			ReleaseStretchWithFiller();
		}
		if (insideEvent) {
			return ResultStatus::ok;
		}

		if (i2c_del_slave_device(slaveHandle) != ESP_OK) {
			return ResultStatus::error;
		}

		slaveHandle = nullptr;
		return ResultStatus::ok;
#else
		return ResultStatus::notSupported;
#endif
	}


	// A slave cut off mid-byte by a reset can hold SDA low, and every transaction then times out. Clocking SCL with SDA
	// released lets the slave finish its byte, and a STOP returns the bus to idle. This must run before the driver
	// creates the bus, because the driver owns the pins from then on.
	ResultStatus RecoverBus() {
		gpio_num_t sda = static_cast<gpio_num_t>(sdaPin);
		gpio_num_t scl = static_cast<gpio_num_t>(sclPin);
		const uint32 halfPeriodUs = 5;
		const uint8 pulseCount = 9;

		gpio_set_direction(scl, GPIO_MODE_INPUT_OUTPUT_OD);
		gpio_set_direction(sda, GPIO_MODE_INPUT_OUTPUT_OD);
		if (parameters.analogFilter) {
			gpio_pullup_dis(sda);
			gpio_pullup_dis(scl);
		} else {
			gpio_pullup_en(sda);
			gpio_pullup_en(scl);
		}
		gpio_set_level(scl, 1);
		gpio_set_level(sda, 1);
		esp_rom_delay_us(halfPeriodUs);

		// Nine clocks even when SDA already reads high: a slave reset in the middle of a byte can release SDA between two
		// bits and still need the clocks to finish the byte and its ACK slot.
		for (uint8 pulse = 0; pulse < pulseCount; pulse++) {
			gpio_set_level(scl, 0);
			esp_rom_delay_us(halfPeriodUs);
			gpio_set_level(scl, 1);
			esp_rom_delay_us(halfPeriodUs);
		}

		if (gpio_get_level(sda) == 0 || gpio_get_level(scl) == 0) {
			return ResultStatus::error;
		}

		gpio_set_level(scl, 0);
		gpio_set_level(sda, 0);
		esp_rom_delay_us(halfPeriodUs);
		gpio_set_level(scl, 1);
		esp_rom_delay_us(halfPeriodUs);
		gpio_set_level(sda, 1);
		esp_rom_delay_us(halfPeriodUs);
		return ResultStatus::ok;
	}


private:
	// The release that Deinitialization() and Initialization() share: the worker, the attached devices, then the bus this adapter created. The
	// worker goes first, so no transfer runs on a device that is removed (StopWorker).
	ResultStatus ReleaseHandles() {
		ResultStatus workerStatus = StopWorker();
		if (workerStatus != ResultStatus::ok) {
			return workerStatus;
		}

#if VHAL_ESP_I2C_SLAVE_ENABLED
		if (slaveHandle != nullptr) {
			ResultStatus stopStatus = StopSlaveListen();
			if (stopStatus != ResultStatus::ok) {
				return stopStatus;
			}
		}
#endif

		for (uint8 i = 0; i < maxDevices; i++) {
			if (devHandles[i]) {
				if (i2c_master_bus_rm_device(devHandles[i]) != ESP_OK) {
					return ResultStatus::error;
				}
				devHandles[i] = nullptr;
			}
		}

		if (busHandle) {
			if (i2c_del_master_bus(busHandle) != ESP_OK) {
				return ResultStatus::error;
			}
			busHandle = nullptr;
		}

		return ResultStatus::ok;
	}


	// The slave keeps no master bus: its device is made by StartSlaveListen. The master bus of the port is released first.
	ResultStatus InitializationSlave() {
#if VHAL_ESP_I2C_SLAVE_ENABLED
		ResultStatus status = ReleaseHandles();
		if (status != ResultStatus::ok) {
			return status;
		}
		ResetAsyncState();

		return AfterInitialization();
#else
		return ResultStatus::notSupported;
#endif
	}


#if VHAL_ESP_I2C_SLAVE_ENABLED
	// The driver's interrupt entry points (i2c_slave.h:163: the callbacks run in the ISR). Each makes no blocking call, and returns false since
	// no task is woken.
	static bool OnSlaveRequest(i2c_slave_dev_handle_t, const i2c_slave_request_event_data_t *, void *arg) {
		I2cAdapterESP *adapter = static_cast<I2cAdapterESP *>(arg);
		adapter->HandleRequest();
		return false;
	}


	static bool OnSlaveReceive(i2c_slave_dev_handle_t, const i2c_slave_rx_done_event_data_t *evt, void *arg) {
		I2cAdapterESP *adapter = static_cast<I2cAdapterESP *>(arg);
		adapter->HandleReceive(evt->buffer, evt->length);
		return false;
	}


	// The request interrupt runs for every address match, a write too (i2c_slave_v2.c:134-137, no direction check). The read/write status tells
	// them apart: a write match only clears the stretch, and nothing is filled or reported for it.
	void HandleRequest() {
		i2c_dev_t *hardware = I2C_LL_GET_HW(port);
		if (i2c_ll_slave_get_read_write_status(hardware) != I2C_SLAVE_READ_BY_MASTER) {
			i2c_ll_slave_clear_stretch(hardware);
			return;
		}

		System::CriticalSection(true);
		bool replaying = threadReplaying;
		bool deferred = writeDeferred;
		bool listening = slaveListening;
		if (listening) {
			readStretched = true;
		}
		if (listening && !replaying && !deferred) {
			interruptInEvent = true;
		}
		System::CriticalSection(false);

		if (!listening) {
			ReleaseStretchWithFiller();
			return;
		}

		// A read behind a deferred write waits for the write, and a read during a replay waits for the thread: ReleaseSlave serves it when it
		// gets there (ReplayHold), and the stretch stays up until then.
		if (replaying || deferred) {
			return;
		}

		ServeReadMatch();
		ReleaseInterruptClaim();
	}


	// A write: the receive (i2c_slave_v2.c:121-131 and :167-182). A read address match that follows in the same interrupt is a repeated START,
	// and the read/write status tells it apart, so a write that is followed by one gets no Stop.
	void HandleReceive(const uint8 *bytes, uint32 length) {
		System::CriticalSection(true);
		bool busy = threadReplaying || writeDeferred;
		bool listening = slaveListening;
		if (!busy && listening) {
			interruptInEvent = true;
		}
		System::CriticalSection(false);

		// The bus can not be held on receive (RX_FULL drains at once, i2c_slave_v2.c:142-145), so a write that arrives while another is held,
		// or during a replay, is dropped before any address match is reported.
		if (busy) {
			CallError(Error::OverUnderRun);
			return;
		}
		if (!listening) {
			return;
		}

		ReceiveClaimed(bytes, length);
		ReleaseInterruptClaim();
	}


	// Serves the read whose stretch is up: the address match, then the fill unless the match holds the read. Returns true when the fill ran.
	// Called from the interrupt with its claim, or from ReleaseSlave's replay with threadReplaying set.
	bool ServeReadMatch() {
		EndPendingRead();

		System::CriticalSection(true);
		holdRequested = false;
		inAddressMatch = true;
		System::CriticalSection(false);

		CallSlaveAddressMatch(true);

		System::CriticalSection(true);
		inAddressMatch = false;
		bool held = holdRequested;
		bool listening = slaveListening;
		System::CriticalSection(false);

		if (!listening || held) {
			return false;
		}

		ServeRead();
		return true;
	}


	// Handles a write whose claim is taken. A write that its match holds is kept for ReleaseSlave. A delivered write ends with Stop(false) and
	// EndTransfer, unless a repeated START follows it. A write that a stop ends, or that is oversize, ends with no Stop and no EndTransfer:
	// the error (for the oversize one) is its end.
	void ReceiveClaimed(const uint8 *bytes, uint32 length) {
		EndPendingRead();
		bool stop = i2c_ll_slave_get_read_write_status(I2C_LL_GET_HW(port)) != I2C_SLAVE_READ_BY_MASTER;

		System::CriticalSection(true);
		holdRequested = false;
		inAddressMatch = true;
		System::CriticalSection(false);

		CallSlaveAddressMatch(false);

		System::CriticalSection(true);
		inAddressMatch = false;
		bool held = holdRequested;
		bool listening = slaveListening;
		System::CriticalSection(false);

		if (!listening) {
			return;
		}

		if (!held) {
			for (uint32 index = 0; index < length; index++) {
				CallSlaveRead(bytes[index]);
			}
			if (stop) {
				EndWriteTransfer();
			}
			return;
		}

		// A write longer than the deferred buffer can not be kept. It ends with the error and no Stop or EndTransfer, whether or not a STOP or a
		// repeated START follows it.
		if (length > deferredCapacity) {
			CallError(Error::OverUnderRun);
			return;
		}

		// The buffer belongs to the driver, so the held bytes are copied. The thread reads them only after it sees writeDeferred.
		for (uint32 index = 0; index < length; index++) {
			deferredBytes[index] = bytes[index];
		}

		System::CriticalSection(true);
		deferredLength = length;
		writeDeferredStop = stop;
		writeDeferred = true;
		System::CriticalSection(false);
	}


	// Fills the TX FIFO and clears the stretch, in the order of i2c_slave_write (i2c_slave_v2.c:380-418), without the ring. The reset comes first,
	// so bytes the last master left unread are not sent again. onSlaveWrite is called SOC_I2C_FIFO_LEN times here unless a stop ends the fill, however many bytes the master
	// reads. A read longer than the FIFO gets what the hardware sends from an empty FIFO: the driver's TX_EMPTY handler writes nothing when its
	// ring is empty (i2c_slave_v2.c:74-87), and it only clears the stretch (:139-141). What the master reads past the bytes in the FIFO is not
	// verified on hardware: the spec's 0xFF for this case is not confirmed on ESP32, and a board check is pending.
	//
	// The FIFO writes run outside the driver's spinlock, and that is safe: the stretch holds the bus idle so no transfer is in the FIFO, the TX
	// ring is empty so i2c_slave_handle_tx_fifo only disables TX IT (i2c_slave_v2.c:83-85), and the stretch is cleared last.
	void ServeRead() {
		i2c_dev_t *hardware = I2C_LL_GET_HW(port);
		uint8 fillBytes[fifoLength];

		i2c_ll_txfifo_rst(hardware);
		for (uint8 index = 0; index < fifoLength; index++) {
			fillBytes[index] = CallSlaveWrite();

			// A stop inside the callback ends the fill. The listen is checked after each call, so no further onSlaveWrite runs. The FIFO is
			// left empty and the stretch released, as a stop that lands before the fill does (ReleaseStretchWithFiller).
			System::CriticalSection(true);
			bool stillListening = slaveListening;
			System::CriticalSection(false);
			if (!stillListening) {
				ReleaseStretchWithFiller();
				return;
			}
		}

		// The decision is taken under the lock. A stop that comes after it finds the read served and its end pending. A stop before it finds the
		// stretch up and releases it, so the read is never left stretched.
		System::CriticalSection(true);
		bool listening = slaveListening;
		readStretched = false;
		if (listening) {
			readPendingEnd = true;
		}
		System::CriticalSection(false);

		if (!listening) {
			ReleaseStretchWithFiller();
			return;
		}

		i2c_ll_write_txfifo(hardware, fillBytes, fifoLength);
		i2c_ll_slave_enable_tx_it(hardware);
		i2c_ll_slave_clear_stretch(hardware);
	}


	// The end of a served read, reported at the next event. The driver gives no callback when a read completes on this chip: its COMPLETE
	// handler calls on_request only without the stretch cause (i2c_slave_v2.c:183-190).
	void EndPendingRead() {
		System::CriticalSection(true);
		bool pending = readPendingEnd;
		readPendingEnd = false;
		System::CriticalSection(false);

		if (pending) {
			CallSlaveStop(true);
			CallSlaveEndTransfer();
		}
	}


	// Closes a write that was reported: Stop(false) and EndTransfer.
	void EndWriteTransfer() {
		CallSlaveStop(false);
		CallSlaveEndTransfer();
	}


	// Resets the TX FIFO and clears the stretch, so the master reads an empty FIFO and the bus goes on.
	void ReleaseStretchWithFiller() {
		i2c_dev_t *hardware = I2C_LL_GET_HW(port);
		i2c_ll_txfifo_rst(hardware);
		i2c_ll_slave_clear_stretch(hardware);
	}


	void ReleaseInterruptClaim() {
		System::CriticalSection(true);
		interruptInEvent = false;
		System::CriticalSection(false);
	}


	// True while the listen is on, or a held read or write or a replay is pending. SetParameters is refused then.
	bool SlaveBusy() {
		System::CriticalSection(true);
		bool busy = slaveListening || writeDeferred || readStretched || threadReplaying;
		System::CriticalSection(false);
		return busy;
	}


	// Runs with threadReplaying claimed. It replays the deferred write first, then each waiting read, and ends the claim when no more is left or
	// a match holds again.
	void ReplayHold() {
		System::CriticalSection(true);
		bool writePending = writeDeferred;
		System::CriticalSection(false);

		if (writePending && ReplayWrite()) {
			EndReplay();
			return;
		}

		while (KeepReplayingForStretchedRead()) {
			if (!ServeReadMatch()) {
				EndReplay();
				return;
			}
		}
	}


	// Replays the deferred write: its address match a second time, then the bytes and the end. Returns true when the match holds it again, and the
	// write stays deferred. A stop inside the match has already dropped the write with no Stop, since StopSlaveListen discards a deferred write
	// without an end.
	bool ReplayWrite() {
		System::CriticalSection(true);
		holdRequested = false;
		inAddressMatch = true;
		System::CriticalSection(false);

		CallSlaveAddressMatch(false);

		System::CriticalSection(true);
		inAddressMatch = false;
		bool held = holdRequested;
		bool listening = slaveListening;
		if (listening && !held) {
			writeDeferred = false;
		}
		System::CriticalSection(false);

		if (!listening) {
			return false;
		}
		if (held) {
			return true;
		}

		// The write is no longer deferred and the replay is claimed, so the interrupt drops any write and the buffer is the thread's alone.
		for (uint32 index = 0; index < deferredLength; index++) {
			CallSlaveRead(deferredBytes[index]);
		}
		if (writeDeferredStop) {
			EndWriteTransfer();
		}
		return false;
	}


	// True when a read waits and can be served now. Otherwise the replay ends here, inside the same critical section, so a read that matches
	// after this point sees threadReplaying clear and is served by the interrupt.
	bool KeepReplayingForStretchedRead() {
		System::CriticalSection(true);
		bool keep = readStretched && slaveListening;
		if (!keep) {
			threadReplaying = false;
			replayOwner = nullptr;
		}
		System::CriticalSection(false);
		return keep;
	}


	void EndReplay() {
		System::CriticalSection(true);
		threadReplaying = false;
		replayOwner = nullptr;
		System::CriticalSection(false);
	}
#endif


	// One blocking write, shared by the blocking call and the worker. addressSize 0 sends the data bytes alone, as a raw write does. A register
	// address is sent first, the high byte before the low byte when addressSize is 2.
	esp_err_t Transmit(i2c_master_dev_handle_t handle, uint16 address, uint8 addressSize, uint8 *writeData, uint32 dataSize) {
		if (addressSize == 0) {
			return i2c_master_transmit(handle, writeData, dataSize, timeout);
		}

		uint8 addrBuf[2];
		uint32 addrLen = 0;

		if (addressSize == 2) {
			addrBuf[addrLen++] = ByteConverter::GetHigh(address);
		}
		addrBuf[addrLen++] = ByteConverter::GetLow(address);

		if (dataSize == 0) {
			return i2c_master_transmit(handle, addrBuf, addrLen, timeout);
		}

		i2c_master_transmit_multi_buffer_info_t bufferInfo[2];
		bufferInfo[0].write_buffer = addrBuf;
		bufferInfo[0].buffer_size = addrLen;
		bufferInfo[1].write_buffer = writeData;
		bufferInfo[1].buffer_size = dataSize;

		return i2c_master_multi_buffer_transmit(handle, bufferInfo, 2, timeout);
	}


	// One blocking read, shared by the blocking call and the worker. addressSize 0 reads the data alone. A register address is written
	// first, then the data is read after a repeated START.
	esp_err_t Receive(i2c_master_dev_handle_t handle, uint16 address, uint8 addressSize, uint8 *readData, uint32 dataSize) {
		if (addressSize == 0) {
			return i2c_master_receive(handle, readData, dataSize, timeout);
		}

		uint8 addrBuf[2];
		uint32 addrLen = 0;

		if (addressSize == 2) {
			addrBuf[addrLen++] = ByteConverter::GetHigh(address);
		}
		addrBuf[addrLen++] = ByteConverter::GetLow(address);

		return i2c_master_transmit_receive(handle, addrBuf, addrLen, readData, dataSize, timeout);
	}


	// Maps the IDF result of a transfer to the closest Error. The IDF is ESP-IDF v5.5.2, esp_driver_i2c/i2c_master.c. A NACK, a
	// hardware timeout and a lost arbitration all end with one code, ESP_ERR_INVALID_STATE, so the result can not tell them apart:
	// - a NACK sets the status to ACK_ERROR and the event to NACK (:780-782);
	// - a hardware timeout, and a lost arbitration (:783), set the status to TIMEOUT (:784-785);
	// - the transfer returns ESP_ERR_INVALID_STATE when its status is not DONE (:709-710). A software timeout of the wait also sets the
	//   status to TIMEOUT (:543, :609), and reaches the same return.
	// All of them map to AcknowledgeFailure, which is therefore not exact for a timeout or a lost arbitration. The links treat every Error
	// as a failed transfer, so the difference does not change their behaviour.
	// ESP_ERR_TIMEOUT is returned only when the transfer does not get the bus lock within the timeout (:990-991): the bus is held, so Busy.
	// Any other result is MisplacedStartStop.
	static Error ErrorOf(esp_err_t result) {
		if (result == ESP_ERR_INVALID_STATE) {
			return Error::AcknowledgeFailure;
		}
		if (result == ESP_ERR_TIMEOUT) {
			return Error::Busy;
		}
		return Error::MisplacedStartStop;
	}


	// Starts one asynchronous transfer. The checks are those of the blocking call, with busy in slave mode. A start while a transfer runs
	// returns busy, and the request is stored and the state set to busy in one critical section, so two starts can not both take the bus.
	ResultStatus StartAsync(uint8 device, uint16 address, uint8 addressSize, uint8 *data, uint32 dataSize, bool isRead) {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}
		if (parameters.mode == Mode::Slave) {
			return ResultStatus::busy;
		}
		if (busHandle == nullptr) {
			return ResultStatus::noInit;
		}

		i2c_master_dev_handle_t handle;
		ResultStatus status = EnsureDeviceHandle(device, handle);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = EnsureWorker();
		if (status != ResultStatus::ok) {
			return status;
		}

		// The check and the store are one step with the stop's check and set (TryRequestWorkerStop). A stop that is set first refuses this start,
		// and a start that stores first makes the stop wait, since the stop sees busy. A start also refuses when the worker is gone.
		bool refused = false;
		System::CriticalSection(true);
		if (state == ResultStatus::busy || workerStopping || workerHandle == nullptr) {
			refused = true;
		} else {
			pendingRequest.handle = handle;
			pendingRequest.address = address;
			pendingRequest.addressSize = addressSize;
			pendingRequest.isRead = isRead;
			pendingRequest.data = data;
			pendingRequest.size = dataSize;
			requestPending = true;
			state = ResultStatus::busy;
		}
		System::CriticalSection(false);

		if (refused) {
			return ResultStatus::busy;
		}

		xTaskNotifyGive(workerHandle);
		return ResultStatus::ok;
	}


	// Creates the worker on the first asynchronous call. A worker that a Deinitialization is stopping keeps its handle until it has left:
	// a start then gets busy while it is still leaving, and takes a new worker once the old one has exited.
	ResultStatus EnsureWorker() {
		if (workerHandle != nullptr) {
			if (!IsWorkerStopping()) {
				return ResultStatus::ok;
			}
			if (!IsWorkerExited()) {
				return ResultStatus::busy;
			}

			workerHandle = nullptr;
			System::CriticalSection(true);
			workerStopping = false;
			workerExited = false;
			System::CriticalSection(false);
		}

		BaseType_t created = xTaskCreate(
			RunWorker,
			"i2c_async",
			asyncTaskStackSize,
			this,
			asyncTaskPriority,
			&workerHandle
		);

		return (created == pdTRUE) ? ResultStatus::ok : ResultStatus::error;
	}


	// Ends the worker before the bus or the devices are released (ReleaseHandles). Called from the worker itself, it only sets the stop and
	// wakes the worker, which leaves once the callback returns, so it never waits for itself. From another task it first waits,
	// within the timeout plus workerExitMarginMs, until no transfer runs, and sets the stop in the same critical section that sees that. If
	// the transfer does not end in time, it returns timeout and changes nothing. Then it waits for the worker to exit and clears the handle.
	ResultStatus StopWorker() {
		if (workerHandle == nullptr) {
			return ResultStatus::ok;
		}

		if (xTaskGetCurrentTaskHandle() == workerHandle) {
			RequestWorkerStop();
			return ResultStatus::ok;
		}

		const uint32 limitMs = timeout + workerExitMarginMs;
		if (!IsWorkerStopping()) {
			bool done = WaitForYield(
				[this]() -> bool {
					return TryRequestWorkerStop();
				},
				limitMs
			);
			if (!done) {
				return ResultStatus::timeout;
			}
			xTaskNotifyGive(workerHandle);
		}

		bool exited = WaitForYield(
			[this]() -> bool {
				return IsWorkerExited();
			},
			limitMs
		);
		if (!exited) {
			return ResultStatus::timeout;
		}

		workerHandle = nullptr;
		System::CriticalSection(true);
		workerStopping = false;
		workerExited = false;
		System::CriticalSection(false);
		return ResultStatus::ok;
	}


	// Sets the stop and leaves the worker to exit when it wakes.
	void RequestWorkerStop() {
		System::CriticalSection(true);
		workerStopping = true;
		System::CriticalSection(false);
		xTaskNotifyGive(workerHandle);
	}


	// Brings the asynchronous state to its start, after the release of the worker. A worker that is still leaving keeps its stop and its
	// handle, and EnsureWorker waits for it, so the stop flags are cleared only when no worker is left.
	void ResetAsyncState() {
		System::CriticalSection(true);
		requestPending = false;
		state = ResultStatus::ready;
		if (workerHandle == nullptr) {
			workerStopping = false;
			workerExited = false;
		}
		System::CriticalSection(false);
	}


	// Sets the stop only when no transfer is running. The check and the stop are one step, so a start can not slip in between them.
	bool TryRequestWorkerStop() {
		System::CriticalSection(true);
		bool idle = state != ResultStatus::busy;
		if (idle) {
			workerStopping = true;
		}
		System::CriticalSection(false);
		return idle;
	}


	bool IsWorkerStopping() {
		System::CriticalSection(true);
		bool stopping = workerStopping;
		System::CriticalSection(false);
		return stopping;
	}


	bool IsWorkerExited() {
		System::CriticalSection(true);
		bool exited = workerExited;
		System::CriticalSection(false);
		return exited;
	}


	// The state is written by the worker and read by the callers, which may run on the other core. The critical section is a lock between the
	// cores, so a caller that sees the end of a transfer also sees the bytes that the worker received before it.
	ResultStatus ReadState() {
		System::CriticalSection(true);
		ResultStatus current = state;
		System::CriticalSection(false);
		return current;
	}


	void StoreState(ResultStatus value) {
		System::CriticalSection(true);
		state = value;
		System::CriticalSection(false);
	}


	static void RunWorker(void *argument) {
		I2cAdapterESP *self = static_cast<I2cAdapterESP *>(argument);
		self->WorkerLoop();
	}


	// Waits for a start or a stop. A wake with no request is ignored. A stop ends the loop: the worker sets the exited flag and deletes itself.
	// A transfer runs the blocking call, then sets the state to ready or error, and calls the callback for the result.
	void WorkerLoop() {
		while (true) {
			ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

			System::CriticalSection(true);
			bool stopping = workerStopping;
			bool pending = requestPending;
			AsyncRequest request = pendingRequest;
			requestPending = false;
			System::CriticalSection(false);

			if (stopping) {
				// A stop can not come with a request pending from the start path, since that path refuses once the stop is set. If one is pending
				// all the same, it is failed here, so state does not stay busy and a waiter is released.
				if (pending) {
					StoreState(ResultStatus::error);
					if (onError != nullptr) {
						onError(Error::Busy);
					}
				}

				System::CriticalSection(true);
				workerExited = true;
				System::CriticalSection(false);
				vTaskDelete(nullptr);
				return;
			}
			if (!pending) {
				continue;
			}

			esp_err_t result = ESP_FAIL;
			if (request.isRead) {
				result = Receive(request.handle, request.address, request.addressSize, request.data, request.size);
			} else {
				result = Transmit(request.handle, request.address, request.addressSize, request.data, request.size);
			}

			if (result == ESP_OK) {
				StoreState(ResultStatus::ready);
				if (onComplete != nullptr) {
					onComplete();
				}
			} else {
				StoreState(ResultStatus::error);
				if (onError != nullptr) {
					onError(ErrorOf(result));
				}
			}
		}
	}


	ResultStatus EnsureDeviceHandle(uint8 address, i2c_master_dev_handle_t &handle) {
		if (address >= maxDevices) {
			return ResultStatus::badAddress;
		}

		if (devHandles[address]) {
			handle = devHandles[address];
			return ResultStatus::ok;
		}

		i2c_device_config_t dev_config = {};
		dev_config.dev_addr_length = (parameters.addressingMode == AddressingMode::B10)
			? I2C_ADDR_BIT_LEN_10
			: I2C_ADDR_BIT_LEN_7;
		dev_config.device_address = address;
		dev_config.scl_speed_hz = static_cast<uint32>(parameters.speed) * 1000;

		if (i2c_master_bus_add_device(busHandle, &dev_config, &devHandles[address]) != ESP_OK) {
			return ResultStatus::error;
		}

		handle = devHandles[address];
		return ResultStatus::ok;
	}
};
