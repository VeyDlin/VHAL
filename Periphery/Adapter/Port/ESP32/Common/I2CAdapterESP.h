#pragma once
#include <Adapter/I2CAdapter.h>
#include <Utilities/Data/ByteConverter.h>


using AI2C = class I2CAdapterESP;


class I2CAdapterESP : public I2CAdapter<void> {
protected:
	i2c_master_bus_handle_t busHandle = nullptr;

	static constexpr uint8 maxDevices = 128;
	i2c_master_dev_handle_t devHandles[maxDevices] = {};

	i2c_port_num_t port = I2C_NUM_0;
	int sdaPin = -1;
	int sclPin = -1;


public:
	I2CAdapterESP() = default;

	I2CAdapterESP(i2c_port_num_t i2cPort, int sda, int scl)
		: port(i2cPort), sdaPin(sda), sclPin(scl) { }

	~I2CAdapterESP() override {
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


protected:
	ResultStatus Initialization() override {
		auto status = BeforeInitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		if (parameters.mode == Mode::Slave) {
			return ResultStatus::notSupported;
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
