#pragma once
// Desktop stand-in for ESP-IDF's esp_driver_i2c/include/driver/i2c_master.h (v5.5.2): the bus and device configs, the handles,
// and the master calls the I2C adapter makes. The model keeps one bus per port and the devices attached to it. A port with a bus
// refuses a second bus, as the driver does, so a bus created by another owner is seen by the adapter as a failed create. Like
// i2c_del_master_bus(), the model refuses to delete a bus that still has devices, and i2c_master_bus_rm_device() frees the device.
// failCall names one call that fails once. transferResult is what a transfer call returns for a valid handle. A transfer counts itself in
// transfersStarted, and while transfersHeld is set it waits until the hold is released (I2cStubHoldTransfers).
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

#include "driver/gpio.h"
#include "esp_err.h"
#include "esp_rom_sys.h"


typedef enum {
	I2C_NUM_0 = 0,
	I2C_NUM_1 = 1,
} i2c_port_num_t;


typedef enum {
	I2C_CLK_SRC_DEFAULT = 0,
} i2c_clock_source_t;


typedef enum {
	I2C_ADDR_BIT_LEN_7 = 0,
	I2C_ADDR_BIT_LEN_10 = 1,
} i2c_addr_bit_len_t;


typedef struct {
	i2c_port_num_t i2c_port;
	gpio_num_t sda_io_num;
	gpio_num_t scl_io_num;
	i2c_clock_source_t clk_source;
	uint8_t glitch_ignore_cnt;
	struct {
		uint32_t enable_internal_pullup : 1;
	} flags;
} i2c_master_bus_config_t;


typedef struct {
	i2c_addr_bit_len_t dev_addr_length;
	uint16_t device_address;
	uint32_t scl_speed_hz;
} i2c_device_config_t;


typedef struct {
	const uint8_t *write_buffer;
	size_t buffer_size;
} i2c_master_transmit_multi_buffer_info_t;


struct i2c_master_bus_t {
	bool inUse = false;
	i2c_port_num_t port = I2C_NUM_0;
	uint32_t deviceCount = 0;
};


struct i2c_master_dev_t {
	bool inUse = false;
	i2c_master_bus_t *bus = nullptr;
	uint16_t address = 0;
};


typedef i2c_master_bus_t *i2c_master_bus_handle_t;
typedef i2c_master_dev_t *i2c_master_dev_handle_t;


struct I2cStubRegistry {
	std::array<i2c_master_bus_t, 2> buses = {};
	std::array<i2c_master_dev_t, 8> devices = {};
	std::vector<std::string> calls;
	const char *failCall = nullptr;
	esp_err_t transferResult = ESP_OK;
	std::atomic<uint32_t> transfersStarted{ 0 };
	std::atomic<bool> transfersHeld{ false };
	// The bytes the transfers sent, in order: the write part of each transfer, and each buffer of a multi-buffer transmit.
	std::vector<uint8_t> transmittedBytes;
};


inline I2cStubRegistry i2cStubRegistry;


// Holds every transfer call until the hold is released. The test releases it, so a call that waits never outlives the test.
inline void I2cStubHoldTransfers(bool hold) {
	i2cStubRegistry.transfersHeld = hold;
}


// The part every transfer call shares: the handle check, the count, and the hold. The result is transferResult. A call with a write part
// records its bytes first, through I2cStubRecordWrite, so a transfer is counted and held once however many buffers it has.
inline esp_err_t I2cStubTransfer(i2c_master_dev_handle_t handle) {
	if (handle == nullptr || !handle->inUse) {
		return ESP_ERR_INVALID_STATE;
	}
	i2cStubRegistry.transfersStarted++;
	while (i2cStubRegistry.transfersHeld) {
		std::this_thread::sleep_for(std::chrono::microseconds(100));
	}
	return i2cStubRegistry.transferResult;
}


inline void I2cStubRecordWrite(const uint8_t *writeBuffer, size_t writeSize) {
	if (writeBuffer != nullptr) {
		i2cStubRegistry.transmittedBytes.insert(i2cStubRegistry.transmittedBytes.end(), writeBuffer, writeBuffer + writeSize);
	}
}


inline bool I2cStubFails(const char *name) {
	if (i2cStubRegistry.failCall != nullptr && std::string(i2cStubRegistry.failCall) == name) {
		i2cStubRegistry.failCall = nullptr;
		return true;
	}

	return false;
}


inline esp_err_t i2c_new_master_bus(const i2c_master_bus_config_t *bus_config, i2c_master_bus_handle_t *ret_bus_handle) {
	i2cStubRegistry.calls.push_back("i2c_new_master_bus");
	for (const i2c_master_bus_t &bus : i2cStubRegistry.buses) {
		if (bus.inUse && bus.port == bus_config->i2c_port) {
			return ESP_ERR_INVALID_STATE;
		}
	}
	for (i2c_master_bus_t &bus : i2cStubRegistry.buses) {
		if (!bus.inUse) {
			bus.inUse = true;
			bus.port = bus_config->i2c_port;
			bus.deviceCount = 0;
			*ret_bus_handle = &bus;
			return ESP_OK;
		}
	}
	return ESP_ERR_NO_MEM;
}


// The driver refuses to delete a bus that still has devices (esp_driver_i2c/i2c_master.c, i2c_del_master_bus).
inline esp_err_t i2c_del_master_bus(i2c_master_bus_handle_t bus_handle) {
	i2cStubRegistry.calls.push_back("i2c_del_master_bus");
	if (I2cStubFails("i2c_del_master_bus")) {
		return ESP_FAIL;
	}
	if (bus_handle == nullptr || !bus_handle->inUse) {
		return ESP_ERR_INVALID_ARG;
	}
	if (bus_handle->deviceCount > 0) {
		return ESP_ERR_INVALID_STATE;
	}
	bus_handle->inUse = false;
	return ESP_OK;
}


inline esp_err_t i2c_master_bus_add_device(i2c_master_bus_handle_t bus_handle, const i2c_device_config_t *dev_config, i2c_master_dev_handle_t *ret_handle) {
	if (bus_handle == nullptr || !bus_handle->inUse) {
		return ESP_ERR_INVALID_ARG;
	}
	for (i2c_master_dev_t &device : i2cStubRegistry.devices) {
		if (!device.inUse) {
			device.inUse = true;
			device.bus = bus_handle;
			device.address = dev_config->device_address;
			bus_handle->deviceCount++;
			*ret_handle = &device;
			return ESP_OK;
		}
	}
	return ESP_ERR_NO_MEM;
}


inline esp_err_t i2c_master_bus_rm_device(i2c_master_dev_handle_t handle) {
	i2cStubRegistry.calls.push_back("i2c_master_bus_rm_device");
	if (I2cStubFails("i2c_master_bus_rm_device")) {
		return ESP_FAIL;
	}
	if (handle == nullptr || !handle->inUse) {
		return ESP_ERR_INVALID_ARG;
	}
	handle->bus->deviceCount--;
	handle->inUse = false;
	return ESP_OK;
}


inline esp_err_t i2c_master_probe(i2c_master_bus_handle_t bus_handle, uint16_t address, int xfer_timeout_ms) {
	(void)address;
	(void)xfer_timeout_ms;
	return (bus_handle != nullptr && bus_handle->inUse) ? ESP_OK : ESP_ERR_INVALID_STATE;
}


inline esp_err_t i2c_master_transmit(i2c_master_dev_handle_t handle, const uint8_t *write_buffer, size_t write_size, int xfer_timeout_ms) {
	(void)xfer_timeout_ms;
	if (handle == nullptr || !handle->inUse) {
		return ESP_ERR_INVALID_STATE;
	}
	I2cStubRecordWrite(write_buffer, write_size);
	return I2cStubTransfer(handle);
}


inline esp_err_t i2c_master_receive(i2c_master_dev_handle_t handle, uint8_t *read_buffer, size_t read_size, int xfer_timeout_ms) {
	(void)read_buffer;
	(void)read_size;
	(void)xfer_timeout_ms;
	return I2cStubTransfer(handle);
}


inline esp_err_t i2c_master_transmit_receive(i2c_master_dev_handle_t handle, const uint8_t *write_buffer, size_t write_size, uint8_t *read_buffer, size_t read_size, int xfer_timeout_ms) {
	(void)read_buffer;
	(void)read_size;
	(void)xfer_timeout_ms;
	if (handle == nullptr || !handle->inUse) {
		return ESP_ERR_INVALID_STATE;
	}
	I2cStubRecordWrite(write_buffer, write_size);
	return I2cStubTransfer(handle);
}


inline esp_err_t i2c_master_multi_buffer_transmit(i2c_master_dev_handle_t handle, i2c_master_transmit_multi_buffer_info_t *buffers, size_t buffer_count, int xfer_timeout_ms) {
	(void)xfer_timeout_ms;
	if (handle == nullptr || !handle->inUse) {
		return ESP_ERR_INVALID_STATE;
	}
	for (size_t index = 0; index < buffer_count; index++) {
		I2cStubRecordWrite(buffers[index].write_buffer, buffers[index].buffer_size);
	}
	return I2cStubTransfer(handle);
}
