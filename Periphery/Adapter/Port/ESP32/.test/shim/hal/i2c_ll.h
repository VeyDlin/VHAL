#pragma once
// Desktop stand-in for the I2C LL functions of ESP-IDF v5.5.2 (components/hal/esp32c6/include/hal/i2c_ll.h) that the ESP32 slave
// adapter calls: i2c_ll_txfifo_rst (:223), i2c_ll_write_txfifo (:649), i2c_ll_slave_clear_stretch (:973),
// i2c_ll_slave_get_read_write_status (:1023), i2c_ll_slave_enable_tx_it (:1206) and I2C_LL_GET_HW (:72). The hardware keeps the
// TX FIFO, the stretch and the read/write status. Every call is recorded in order in i2cHardwareStub.calls, and the driver model
// (driver/i2c_slave.h) records its own events in the same list, so a test can check the order of both.
#include <cstdint>
#include <string>
#include <vector>


typedef enum {
	I2C_SLAVE_WRITE_BY_MASTER = 0,
	I2C_SLAVE_READ_BY_MASTER = 1,
} i2c_slave_read_write_status_t;


struct i2c_dev_t {
};


struct I2cHardwareStub {
	i2c_dev_t device;
	std::vector<std::string> calls;
	std::vector<uint8_t> txFifo;
	bool stretched = false;
	i2c_slave_read_write_status_t readWriteStatus = I2C_SLAVE_WRITE_BY_MASTER;
};


inline I2cHardwareStub i2cHardwareStub;


#define I2C_LL_GET_HW(i2c_num) (&i2cHardwareStub.device)


inline void i2c_ll_txfifo_rst(i2c_dev_t *hw) {
	(void)hw;
	i2cHardwareStub.calls.push_back("i2c_ll_txfifo_rst");
	i2cHardwareStub.txFifo.clear();
}


inline void i2c_ll_write_txfifo(i2c_dev_t *hw, const uint8_t *ptr, uint8_t len) {
	(void)hw;
	i2cHardwareStub.calls.push_back("i2c_ll_write_txfifo:" + std::to_string(len));
	for (uint8_t index = 0; index < len; index++) {
		i2cHardwareStub.txFifo.push_back(ptr[index]);
	}
}


inline void i2c_ll_slave_enable_tx_it(i2c_dev_t *hw) {
	(void)hw;
	i2cHardwareStub.calls.push_back("i2c_ll_slave_enable_tx_it");
}


inline void i2c_ll_slave_clear_stretch(i2c_dev_t *dev) {
	(void)dev;
	i2cHardwareStub.calls.push_back("i2c_ll_slave_clear_stretch");
	i2cHardwareStub.stretched = false;
}


inline i2c_slave_read_write_status_t i2c_ll_slave_get_read_write_status(i2c_dev_t *hw) {
	(void)hw;
	i2cHardwareStub.calls.push_back("i2c_ll_slave_get_read_write_status");
	return i2cHardwareStub.readWriteStatus;
}
