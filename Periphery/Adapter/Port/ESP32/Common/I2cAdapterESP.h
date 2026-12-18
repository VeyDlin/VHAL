#pragma once
#include <Adapter/I2cAdapter.h>
#include <Utilities/Data/ByteConverter.h>
#include "sdkconfig.h"
#include "soc/soc_caps.h"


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
#if VHAL_ESP_I2C_SLAVE_ENABLED
	// The FIFO length the adapter fills on a read, and the largest write it holds while a hold defers it.
	static constexpr uint8 fifoLength = SOC_I2C_FIFO_LEN;
	static constexpr uint32 deferredCapacity = 64U;

	// The depth of the driver's receive ring and receive buffer (i2c_slave_v2.c:274-285). A write longer than this loses its tail, because
	// the driver drops a byte that does not fit the ring without a report (i2c_slave_v2.c:102-105).
	static constexpr uint32 receiveBufferDepth = 256U;

	// The slave device of the driver. Only the thread changes it, and the interrupt does not read it.
	i2c_slave_dev_handle_t slaveHandle = nullptr;

	// The state the interrupt and the thread share. Each is volatile, and ReleaseSlave takes the hold in one critical section.
	volatile bool slaveListening = false;
	volatile bool inEvent = false;
	volatile bool inAddressMatch = false;
	volatile bool holdRequested = false;
	volatile bool readStretched = false;
	volatile bool readPendingEnd = false;
	volatile bool writeDeferred = false;
	volatile bool writeDeferredStop = false;
	volatile bool replaying = false;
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


	ResultStatus WriteByteArray(uint8 device, uint16 address, uint8 addressSize, uint8* writeData, uint32 dataSize) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}
		if (busHandle == nullptr) {
			return ResultStatus::noInit;
		}

		i2c_master_dev_handle_t handle;
		auto status = EnsureDeviceHandle(device, handle);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (addressSize == 0) {
			if (i2c_master_transmit(handle, writeData, dataSize, timeout) != ESP_OK) {
				return ResultStatus::error;
			}
			return ResultStatus::ok;
		}

		uint8 addrBuf[2];
		uint32 addrLen = 0;

		if (addressSize == 2) {
			addrBuf[addrLen++] = ByteConverter::GetHigh(address);
		}
		addrBuf[addrLen++] = ByteConverter::GetLow(address);

		if (dataSize == 0) {
			if (i2c_master_transmit(handle, addrBuf, addrLen, timeout) != ESP_OK) {
				return ResultStatus::error;
			}
			return ResultStatus::ok;
		}

		i2c_master_transmit_multi_buffer_info_t bufferInfo[2];
		bufferInfo[0].write_buffer = addrBuf;
		bufferInfo[0].buffer_size = addrLen;
		bufferInfo[1].write_buffer = writeData;
		bufferInfo[1].buffer_size = dataSize;

		if (i2c_master_multi_buffer_transmit(handle, bufferInfo, 2, timeout) != ESP_OK) {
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

		i2c_master_dev_handle_t handle;
		auto status = EnsureDeviceHandle(device, handle);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (addressSize == 0) {
			if (i2c_master_receive(handle, readData, dataSize, timeout) != ESP_OK) {
				return ResultStatus::error;
			}
			return ResultStatus::ok;
		}

		uint8 addrBuf[2];
		uint32 addrLen = 0;

		if (addressSize == 2) {
			addrBuf[addrLen++] = ByteConverter::GetHigh(address);
		}
		addrBuf[addrLen++] = ByteConverter::GetLow(address);

		if (i2c_master_transmit_receive(handle, addrBuf, addrLen, readData, dataSize, timeout) != ESP_OK) {
			return ResultStatus::error;
		}

		return ResultStatus::ok;
	}


	ResultStatus WriteByteArrayAsync(uint8, uint16, uint8, uint8 *, uint32) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}
		return ResultStatus::notSupported;
	}


	ResultStatus ReadByteArrayAsync(uint8, uint16, uint8, uint8 *, uint32) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}
		return ResultStatus::notSupported;
	}


	// The port holds the bus after an address match: the stretch of a read waits for ReleaseSlave, and a write is copied and delivered then.
	virtual bool SupportsSlaveHold() const override {
#if VHAL_ESP_I2C_SLAVE_ENABLED
		return true;
#else
		return false;
#endif
	}


	// Valid only inside onSlaveAddressMatch, where inAddressMatch is set. A read is then not filled until ReleaseSlave, and a write is
	// copied and delivered at ReleaseSlave. Outside the callback it returns busy.
	virtual ResultStatus HoldSlave() override {
#if VHAL_ESP_I2C_SLAVE_ENABLED
		if (!inAddressMatch) {
			return ResultStatus::busy;
		}

		holdRequested = true;
		return ResultStatus::ok;
#else
		return ResultStatus::notSupported;
#endif
	}


	// Called from a thread. Takes the hold in one critical section, then replays it: the deferred write, then the waiting read, each with
	// its address match a second time. A replayed match may hold again. Outside a hold it returns ok and does nothing.
	virtual ResultStatus ReleaseSlave() override {
#if VHAL_ESP_I2C_SLAVE_ENABLED
		System::CriticalSection(true);
		bool hasHold = !replaying && (writeDeferred || readStretched);
		if (hasHold) {
			replaying = true;
		}
		System::CriticalSection(false);

		if (hasHold) {
			inEvent = true;
			ReplayHold();
			inEvent = false;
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
	// a stop inside a callback can not delete it, so the next call from a thread does.
	virtual ResultStatus StartSlaveListen() override {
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

		slaveListening = true;
		return ResultStatus::ok;
#else
		return ResultStatus::notSupported;
#endif
	}


	// Ends the listen. A pending read end is reported first. A read held by the stretch is released: the TX FIFO is reset and the stretch
	// cleared, so the master reads filler. A held write is discarded. Inside a callback the device is kept (see StartSlaveListen).
	virtual ResultStatus StopSlaveListen() override {
#if VHAL_ESP_I2C_SLAVE_ENABLED
		if (slaveHandle == nullptr) {
			return ResultStatus::ok;
		}

		EndPendingRead();
		slaveListening = false;
		writeDeferred = false;
		if (readStretched) {
			readStretched = false;
			ReleaseStretchWithFiller();
		}

		if (inEvent) {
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
	// The release that Deinitialization() and Initialization() share: the attached devices, then the bus this adapter created.
	ResultStatus ReleaseHandles() {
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

		return AfterInitialization();
#else
		return ResultStatus::notSupported;
#endif
	}


#if VHAL_ESP_I2C_SLAVE_ENABLED
	// The driver's interrupt entry points (i2c_slave.h:163: the callbacks run in the ISR). They make no blocking call, and they call the
	// user's callbacks only. Each returns false, since no task is woken.
	static bool OnSlaveRequest(i2c_slave_dev_handle_t, const i2c_slave_request_event_data_t *, void *arg) {
		I2cAdapterESP *adapter = static_cast<I2cAdapterESP *>(arg);
		adapter->inEvent = true;
		adapter->HandleRequest();
		adapter->inEvent = false;
		return false;
	}


	static bool OnSlaveReceive(i2c_slave_dev_handle_t, const i2c_slave_rx_done_event_data_t *evt, void *arg) {
		I2cAdapterESP *adapter = static_cast<I2cAdapterESP *>(arg);
		adapter->inEvent = true;
		adapter->HandleReceive(evt->buffer, evt->length);
		adapter->inEvent = false;
		return false;
	}


	// A read: the address match (i2c_slave_v2.c:118-137). The stretch is up, so the read is served now, or it waits for ReleaseSlave.
	void HandleRequest() {
		if (!slaveListening) {
			ReleaseStretchWithFiller();
			return;
		}

		// The deferred write must reach the application before this read is served, so the read waits behind it.
		if (replaying || writeDeferred) {
			readStretched = true;
			return;
		}

		EndPendingRead();
		readStretched = true;
		holdRequested = false;
		inAddressMatch = true;
		CallSlaveAddressMatch(true);
		inAddressMatch = false;

		if (holdRequested || !slaveListening) {
			return;
		}

		ServeRead();
	}


	// A write: the receive (i2c_slave_v2.c:121-131 and :167-182). A read address match that follows in the same interrupt is a repeated
	// START: the read/write status says so, and then there is no Stop for this write.
	void HandleReceive(const uint8 *bytes, uint32 length) {
		if (!slaveListening) {
			return;
		}

		// The bus can not be held on receive (RX_FULL drains at once, i2c_slave_v2.c:142-145), so a write that arrives while another is
		// deferred, or during a replay, is dropped and reported.
		if (replaying || writeDeferred) {
			CallError(Error::OverUnderRun);
			return;
		}

		bool stop = i2c_ll_slave_get_read_write_status(I2C_LL_GET_HW(port)) != I2C_SLAVE_READ_BY_MASTER;

		EndPendingRead();
		holdRequested = false;
		inAddressMatch = true;
		CallSlaveAddressMatch(false);
		inAddressMatch = false;

		if (!slaveListening) {
			return;
		}

		if (!holdRequested) {
			for (uint32 index = 0; index < length; index++) {
				CallSlaveRead(bytes[index]);
			}
			if (stop) {
				CallSlaveStop(false);
				CallSlaveEndTransfer();
			}
			return;
		}

		// A write longer than the deferred buffer can not be kept. It ends with the error, and its transfer is closed with no bytes.
		if (length > deferredCapacity) {
			CallError(Error::OverUnderRun);
			if (stop) {
				CallSlaveStop(false);
				CallSlaveEndTransfer();
			}
			return;
		}

		// The driver reuses its receive buffer, so the held bytes are copied.
		for (uint32 index = 0; index < length; index++) {
			deferredBytes[index] = bytes[index];
		}
		deferredLength = length;
		writeDeferredStop = stop;
		writeDeferred = true;
	}


	// Fills the TX FIFO and clears the stretch, in the order of i2c_slave_write (i2c_slave_v2.c:380-418), without the ring. The reset comes
	// first, so bytes the last master left unread are not sent again. onSlaveWrite is called SOC_I2C_FIFO_LEN times here, however many
	// bytes the master reads. A read longer than the FIFO gets what the hardware sends from an empty FIFO: the driver's TX_EMPTY handler
	// writes nothing when its ring is empty (i2c_slave_v2.c:74-87), and it only clears the stretch (:139-141).
	void ServeRead() {
		i2c_dev_t *hardware = I2C_LL_GET_HW(port);
		uint8 fillBytes[fifoLength];

		i2c_ll_txfifo_rst(hardware);
		for (uint8 index = 0; index < fifoLength; index++) {
			fillBytes[index] = CallSlaveWrite();
		}

		// onSlaveWrite may stop the listen. The fill is then dropped: the FIFO is left empty and the stretch released, and no pending end is kept.
		if (!slaveListening) {
			ReleaseStretchWithFiller();
			readStretched = false;
			return;
		}

		i2c_ll_write_txfifo(hardware, fillBytes, fifoLength);
		i2c_ll_slave_enable_tx_it(hardware);
		i2c_ll_slave_clear_stretch(hardware);

		readStretched = false;
		readPendingEnd = true;
	}


	// The end of a served read, reported at the next event. The driver gives no callback when a read completes on this chip: its
	// COMPLETE handler calls on_request only without the stretch cause (i2c_slave_v2.c:183-190).
	void EndPendingRead() {
		if (!readPendingEnd) {
			return;
		}

		readPendingEnd = false;
		CallSlaveStop(true);
		CallSlaveEndTransfer();
	}


	// Resets the TX FIFO and clears the stretch, so the master reads an empty FIFO and the bus goes on.
	void ReleaseStretchWithFiller() {
		i2c_dev_t *hardware = I2C_LL_GET_HW(port);
		i2c_ll_txfifo_rst(hardware);
		i2c_ll_slave_clear_stretch(hardware);
	}


	// Runs with replaying set, so the interrupt drops a write that arrives meanwhile, and leaves a read that arrives to the loop below.
	void ReplayHold() {
		if (writeDeferred && ReplayWrite()) {
			EndReplay();
			return;
		}

		while (KeepReplayingForStretchedRead()) {
			if (ReplayRead()) {
				EndReplay();
				return;
			}
		}
	}


	// Replays the deferred write: its address match a second time, then the bytes and the Stop. Returns true when the match holds again,
	// and the write stays deferred. A match that stopped the listen drops the write with no bytes.
	bool ReplayWrite() {
		holdRequested = false;
		inAddressMatch = true;
		CallSlaveAddressMatch(false);
		inAddressMatch = false;

		if (holdRequested) {
			return true;
		}

		writeDeferred = false;
		if (!slaveListening) {
			return false;
		}

		for (uint32 index = 0; index < deferredLength; index++) {
			CallSlaveRead(deferredBytes[index]);
		}
		if (writeDeferredStop) {
			CallSlaveStop(false);
			CallSlaveEndTransfer();
		}
		return false;
	}


	// Replays the waiting read: its address match a second time, then the fill. Returns true when the match holds again or the listen stopped.
	bool ReplayRead() {
		EndPendingRead();
		holdRequested = false;
		inAddressMatch = true;
		CallSlaveAddressMatch(true);
		inAddressMatch = false;

		if (holdRequested || !slaveListening) {
			return true;
		}

		ServeRead();
		return false;
	}


	// True when a read waits and can be served now. Otherwise the replay ends here, inside the same critical section, so a read that
	// matches after this point sees replaying clear and is served by the interrupt.
	bool KeepReplayingForStretchedRead() {
		System::CriticalSection(true);
		bool keep = readStretched && !writeDeferred && slaveListening;
		if (!keep) {
			replaying = false;
		}
		System::CriticalSection(false);
		return keep;
	}


	void EndReplay() {
		System::CriticalSection(true);
		replaying = false;
		System::CriticalSection(false);
	}
#endif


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
