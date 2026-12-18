#pragma once
// Desktop stand-in for the version 2 I2C slave driver of ESP-IDF v5.5.2 (components/esp_driver_i2c/include/driver/i2c_slave.h and
// i2c_slave_v2.c). It models the config, the device, the callback registration and the calls the ESP32 slave adapter makes.
// The interrupt is fired by the test. I2cSlaveStubRaiseRequest is the address match of a read: the stretch is raised, then on_request
// runs (i2c_slave_v2.c:118-137). I2cSlaveStubRaiseReceive is the end of a write, or the address match of a read after written bytes:
// on_receive runs with the read/write status of the hardware (i2c_slave_v2.c:121-131 and :167-182). As in the driver, on_receive is
// called only for received bytes, so a probe with no data calls nothing (i2c_slave_v2.c:122 and :171). The driver does not clear the
// stretch of an address match: the adapter does, through its LL call (i2c_slave_v2.c:138 comment).
#include <cstdint>
#include <vector>

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_err.h"
#include "hal/i2c_ll.h"
#include "sdkconfig.h"
#include "soc/soc_caps.h"


#if CONFIG_I2C_ENABLE_SLAVE_DRIVER_VERSION_2

struct i2c_slave_dev_t;
typedef i2c_slave_dev_t *i2c_slave_dev_handle_t;


typedef struct {
	i2c_port_num_t i2c_port;
	gpio_num_t sda_io_num;
	gpio_num_t scl_io_num;
	i2c_clock_source_t clk_source;
	uint32_t send_buf_depth;
	uint32_t receive_buf_depth;
	uint16_t slave_addr;
	i2c_addr_bit_len_t addr_bit_len;
	int intr_priority;
	struct {
		uint32_t allow_pd : 1;
		uint32_t enable_internal_pullup : 1;
	} flags;
} i2c_slave_config_t;


typedef struct {
	uint8_t *buffer;
	uint32_t length;
} i2c_slave_rx_done_event_data_t;


typedef struct {
	int reserved;
} i2c_slave_request_event_data_t;


typedef bool (*i2c_slave_received_callback_t)(i2c_slave_dev_handle_t i2c_slave, const i2c_slave_rx_done_event_data_t *evt_data, void *arg);
typedef bool (*i2c_slave_request_callback_t)(i2c_slave_dev_handle_t i2c_slave, const i2c_slave_request_event_data_t *evt_data, void *arg);


typedef struct {
	i2c_slave_request_callback_t on_request;
	i2c_slave_received_callback_t on_receive;
} i2c_slave_event_callbacks_t;


struct i2c_slave_dev_t {
	bool inUse = false;
	i2c_slave_config_t config = {};
	i2c_slave_event_callbacks_t callbacks = {};
	void *userArg = nullptr;
	std::vector<uint8_t> receiveBuffer;
};


struct I2cSlaveDriverStub {
	i2c_slave_dev_t device;
};


inline I2cSlaveDriverStub i2cSlaveDriverStub;


inline esp_err_t i2c_new_slave_device(const i2c_slave_config_t *slave_config, i2c_slave_dev_handle_t *ret_handle) {
	i2cHardwareStub.calls.push_back("i2c_new_slave_device");
	if (slave_config == nullptr || ret_handle == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}
	if (i2cSlaveDriverStub.device.inUse) {
		return ESP_ERR_INVALID_STATE;
	}

	i2cSlaveDriverStub.device.inUse = true;
	i2cSlaveDriverStub.device.config = *slave_config;
	*ret_handle = &i2cSlaveDriverStub.device;
	return ESP_OK;
}


inline esp_err_t i2c_slave_register_event_callbacks(i2c_slave_dev_handle_t i2c_slave, const i2c_slave_event_callbacks_t *cbs, void *user_data) {
	i2cHardwareStub.calls.push_back("i2c_slave_register_event_callbacks");
	if (i2c_slave == nullptr || cbs == nullptr || !i2c_slave->inUse) {
		return ESP_ERR_INVALID_ARG;
	}

	i2c_slave->callbacks = *cbs;
	i2c_slave->userArg = user_data;
	return ESP_OK;
}


inline esp_err_t i2c_del_slave_device(i2c_slave_dev_handle_t i2c_slave) {
	i2cHardwareStub.calls.push_back("i2c_del_slave_device");
	if (i2c_slave == nullptr || !i2c_slave->inUse) {
		return ESP_ERR_INVALID_ARG;
	}

	i2c_slave->inUse = false;
	i2c_slave->callbacks = {};
	i2c_slave->userArg = nullptr;
	return ESP_OK;
}


// The address match of a transfer, read or write. The driver raises the stretch and calls on_request for either direction
// (i2c_slave_v2.c:134-137 has no direction check); the hardware reports the direction through the read/write status.
inline void I2cSlaveStubRaiseAddressMatch(bool isRead) {
	i2c_slave_dev_t &device = i2cSlaveDriverStub.device;
	if (!device.inUse) {
		return;
	}

	i2cHardwareStub.readWriteStatus = isRead ? I2C_SLAVE_READ_BY_MASTER : I2C_SLAVE_WRITE_BY_MASTER;
	i2cHardwareStub.stretched = true;
	i2cHardwareStub.calls.push_back("driver:on_request");
	if (device.callbacks.on_request != nullptr) {
		i2c_slave_request_event_data_t evt = {};
		simInterruptContext = true;
		device.callbacks.on_request(&device, &evt, device.userArg);
		simInterruptContext = false;
	}
}


// The address match of a read: the common case of I2cSlaveStubRaiseAddressMatch.
inline void I2cSlaveStubRaiseRequest() {
	I2cSlaveStubRaiseAddressMatch(true);
}


// The end of a write (readFollows false), or a write followed by the address match of a read in the same interrupt (readFollows
// true, a repeated START). The hardware reports the read/write status first. A call with no bytes is a probe, which the driver
// does not report.
inline void I2cSlaveStubRaiseReceive(const std::vector<uint8_t> &bytes, bool readFollows) {
	i2c_slave_dev_t &device = i2cSlaveDriverStub.device;
	if (!device.inUse || bytes.empty()) {
		return;
	}

	i2cHardwareStub.readWriteStatus = readFollows ? I2C_SLAVE_READ_BY_MASTER : I2C_SLAVE_WRITE_BY_MASTER;
	device.receiveBuffer = bytes;
	i2c_slave_rx_done_event_data_t evt = {};
	evt.buffer = device.receiveBuffer.data();
	evt.length = static_cast<uint32_t>(device.receiveBuffer.size());
	i2cHardwareStub.calls.push_back("driver:on_receive");
	if (device.callbacks.on_receive != nullptr) {
		simInterruptContext = true;
		device.callbacks.on_receive(&device, &evt, device.userArg);
		simInterruptContext = false;
	}
}


// A write whose bytes are followed by a read in the same interrupt, which is what the driver reports for a repeated START
// (i2c_slave_v2.c:118-137): on_receive runs, then on_request.
inline void I2cSlaveStubRaiseRepeatedStart(const std::vector<uint8_t> &bytes) {
	I2cSlaveStubRaiseReceive(bytes, true);
	I2cSlaveStubRaiseRequest();
}

#endif // CONFIG_I2C_ENABLE_SLAVE_DRIVER_VERSION_2
