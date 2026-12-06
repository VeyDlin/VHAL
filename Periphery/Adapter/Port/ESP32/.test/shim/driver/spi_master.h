#pragma once
// Desktop stand-in for the ESP-IDF SPI master driver API that SPIAdapterESP.h calls. It models the chip-select rules of
// ESP-IDF 5.5.2 and records every transaction and every chip-select window. Each rule cites the ESP-IDF source. A transaction
// runs when it is queued, because a host test has no interrupt context; the result queues keep the driver's order. The model
// assumes one device is selected per host and that a transaction always finishes before the next one is placed.
#include <freertos/FreeRTOS.h>
#include <esp_err.h>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>


// SPI host IDs. The model never reads the value; it uses the ID as an array index.
typedef enum {
	SPI1_HOST = 0,
	SPI2_HOST = 1,
	SPI3_HOST = 2,
	SPI_HOST_MAX = 3,
} spi_host_device_t;


// The driver accepts the DMA channel as an int in C++. The model ignores it.
typedef int spi_dma_chan_t;


enum {
	SPI_DMA_DISABLED = 0,
	SPI_DMA_CH_AUTO = 3,
};


// The device flags and the transaction flag the port uses. The values match esp_driver_spi/include/driver/spi_master.h.
#define SPI_DEVICE_TXBIT_LSBFIRST (1 << 0)
#define SPI_DEVICE_RXBIT_LSBFIRST (1 << 1)
#define SPI_DEVICE_BIT_LSBFIRST (SPI_DEVICE_TXBIT_LSBFIRST | SPI_DEVICE_RXBIT_LSBFIRST)
#define SPI_DEVICE_NO_DUMMY (1 << 6)
#define SPI_TRANS_CS_KEEP_ACTIVE (1 << 8)


struct spi_transaction_t;
typedef void (*transaction_cb_t)(spi_transaction_t *trans);


struct spi_transaction_t {
	uint32_t flags;
	uint16_t cmd;
	uint64_t addr;
	size_t length;
	size_t rxlength;
	uint32_t override_freq_hz;
	void *user;
	const void *tx_buffer;
	void *rx_buffer;
};


struct spi_bus_config_t {
	int mosi_io_num;
	int miso_io_num;
	int sclk_io_num;
	int quadwp_io_num;
	int quadhd_io_num;
	int max_transfer_sz;
	uint32_t flags;
	int intr_flags;
};


struct spi_device_interface_config_t {
	uint8_t mode;
	int clock_speed_hz;
	int spics_io_num;
	uint32_t flags;
	int queue_size;
	transaction_cb_t pre_cb;
	transaction_cb_t post_cb;
};


struct spi_device_t;
typedef spi_device_t *spi_device_handle_t;


// One transaction the model ran. The window flags show which transaction asserted CS and which one released it.
struct SpiModelTransaction {
	const spi_transaction_t *descriptor;
	uint32_t flags;
	size_t txBytes;
	size_t rxBytes;
	bool keepActive;
	bool startedWindow;
	bool closedWindow;
};


// One chip-select window. txBytes holds the bytes the host clocked out while CS was asserted; a read clocks 0xFF because the
// model leaves MOSI idle. A window that is still open at the end of a test is the defect the model is meant to catch.
struct SpiModelWindow {
	int csPin = -1;
	std::vector<uint8_t> txBytes;
	std::vector<uint8_t> rxBytes;
	uint32_t transactionCount = 0;
	bool closed = false;
};


struct spi_device_t {
	bool inUse = false;
	spi_host_device_t host = SPI1_HOST;
	spi_device_interface_config_t config = {};
	std::vector<spi_transaction_t *> completed;
};


struct SpiModelHost {
	bool initialized = false;
	size_t maxTransactionBytes = 0;
	spi_device_handle_t acquiring = nullptr;
	bool csAsserted = false;
	int csPin = -1;
	size_t openWindow = 0;
	bool hasOpenWindow = false;
	spi_transaction_t *pollingTransaction = nullptr;
};


struct SpiMasterModel {
	SpiModelHost hosts[SPI_HOST_MAX] = {};
	spi_device_t devices[8] = {};
	std::vector<SpiModelWindow> windows;
	std::vector<SpiModelTransaction> transactions;
	// The bytes a read transaction returns and the index of the next one. A test sets readReply before the read.
	std::vector<uint8_t> readReply;
	size_t readReplyIndex = 0;
	uint32_t acquireCount = 0;
	uint32_t releaseCount = 0;
	bool removedWhileAcquired = false;
	// Names one call that fails once: spi_bus_free or spi_bus_remove_device.
	const char *failCall = nullptr;
};


inline SpiMasterModel spiMasterModel;


// Clears every model record. A test calls it before it builds an adapter.
inline void ResetSpiMasterModel() {
	spiMasterModel = SpiMasterModel{};
}


inline size_t SpiTransactionByteCount(const spi_transaction_t *trans) {
	return (trans->length + 7) / 8;
}


inline size_t SpiReceiveByteCount(const spi_transaction_t *trans) {
	size_t rxlength = trans->rxlength != 0 ? trans->rxlength : trans->length;
	return (rxlength + 7) / 8;
}


// Runs one transaction and updates the chip-select window. The rules are the facts in notes/idf-facts.md:
// - a transaction asserts CS at its start (spi_master.c:816-838 sets up the transaction and starts it, and
//   spi_hal_iram.c:201 writes the keep-active bit before the start);
// - it leaves CS asserted only with SPI_TRANS_CS_KEEP_ACTIVE (spi_master.c:802, esp32 spi_ll.h:611-613);
// - a transaction without the flag deasserts CS at its end, so an empty one closes the window
//   (spi_master.c:1113-1122 accepts a transaction with no phases).
// The model has no interrupt context and runs the transaction here. That is an assumption, not a driver fact.
inline void SpiRunTransaction(spi_device_handle_t handle, spi_transaction_t *trans) {
	SpiModelHost &host = spiMasterModel.hosts[static_cast<size_t>(handle->host)];
	SpiModelTransaction record = {};
	record.descriptor = trans;
	record.flags = trans->flags;
	record.keepActive = (trans->flags & SPI_TRANS_CS_KEEP_ACTIVE) != 0;
	record.txBytes = SpiTransactionByteCount(trans);
	record.rxBytes = trans->rx_buffer != nullptr ? SpiReceiveByteCount(trans) : 0;

	bool driverChipSelect = handle->config.spics_io_num >= 0;
	if (driverChipSelect) {
		if (!host.csAsserted) {
			host.csAsserted = true;
			host.csPin = handle->config.spics_io_num;
			SpiModelWindow window;
			window.csPin = host.csPin;
			spiMasterModel.windows.push_back(window);
			host.openWindow = spiMasterModel.windows.size() - 1;
			host.hasOpenWindow = true;
			record.startedWindow = true;
		}

		SpiModelWindow &window = spiMasterModel.windows[host.openWindow];
		if (trans->tx_buffer != nullptr) {
			const uint8_t *tx = static_cast<const uint8_t *>(trans->tx_buffer);
			for (size_t index = 0; index < record.txBytes; index++) {
				window.txBytes.push_back(tx[index]);
			}
		} else {
			// spi_master.h:143 calls a NULL tx_buffer "no MOSI phase", and spi_master.rst:129 says the write phase is
			// skipped. In full duplex with a receive buffer the driver still enables MOSI (spi_master.c:772) and loads no
			// TX data (spi_hal_iram.c:238-244), so the hardware shifts the unloaded TX FIFO. The model records 0x00 there.
			// The exact byte is an assumption; the fact is that the driver does not put 0xFF on MOSI, which is the level an
			// SD card needs while it answers.
			for (size_t index = 0; index < record.txBytes; index++) {
				window.txBytes.push_back(0x00);
			}
		}

		if (trans->rx_buffer != nullptr) {
			uint8_t *rx = static_cast<uint8_t *>(trans->rx_buffer);
			for (size_t index = 0; index < record.rxBytes; index++) {
				uint8_t value = 0xFF;
				if (spiMasterModel.readReplyIndex < spiMasterModel.readReply.size()) {
					value = spiMasterModel.readReply[spiMasterModel.readReplyIndex];
					spiMasterModel.readReplyIndex++;
				}
				rx[index] = value;
				window.rxBytes.push_back(value);
			}
		}

		window.transactionCount++;
		if (!record.keepActive) {
			window.closed = true;
			host.csAsserted = false;
			host.hasOpenWindow = false;
			record.closedWindow = true;
		}
	}

	spiMasterModel.transactions.push_back(record);
}


inline esp_err_t spi_bus_initialize(spi_host_device_t host_id, const spi_bus_config_t *bus_config, spi_dma_chan_t) {
	if (host_id >= SPI_HOST_MAX) {
		return ESP_ERR_INVALID_ARG;
	}

	SpiModelHost &host = spiMasterModel.hosts[static_cast<size_t>(host_id)];
	if (host.initialized) {
		return ESP_ERR_INVALID_STATE;
	}

	host.initialized = true;
	// The default for a bus with DMA and no limit is 4092 bytes (spi_common.h, max_transfer_sz).
	if (bus_config != nullptr && bus_config->max_transfer_sz > 0) {
		host.maxTransactionBytes = static_cast<size_t>(bus_config->max_transfer_sz);
	} else {
		host.maxTransactionBytes = 4092;
	}
	return ESP_OK;
}


inline esp_err_t spi_bus_free(spi_host_device_t host_id) {
	if (host_id >= SPI_HOST_MAX) {
		return ESP_ERR_INVALID_ARG;
	}
	if (spiMasterModel.failCall != nullptr && std::strcmp(spiMasterModel.failCall, "spi_bus_free") == 0) {
		spiMasterModel.failCall = nullptr;
		return ESP_FAIL;
	}

	spiMasterModel.hosts[static_cast<size_t>(host_id)] = SpiModelHost{};
	return ESP_OK;
}


inline esp_err_t spi_bus_add_device(spi_host_device_t host_id, const spi_device_interface_config_t *dev_config, spi_device_handle_t *handle) {
	if (host_id >= SPI_HOST_MAX || dev_config == nullptr || handle == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}
	if (!spiMasterModel.hosts[static_cast<size_t>(host_id)].initialized) {
		return ESP_ERR_INVALID_STATE;
	}

	for (spi_device_t &device : spiMasterModel.devices) {
		if (device.inUse) {
			continue;
		}

		device.inUse = true;
		device.host = host_id;
		device.config = *dev_config;
		device.completed.clear();
		*handle = &device;
		return ESP_OK;
	}

	return ESP_ERR_NO_MEM;
}


inline esp_err_t spi_bus_remove_device(spi_device_handle_t handle) {
	if (handle == nullptr || !handle->inUse) {
		return ESP_ERR_INVALID_ARG;
	}
	if (spiMasterModel.failCall != nullptr && std::strcmp(spiMasterModel.failCall, "spi_bus_remove_device") == 0) {
		spiMasterModel.failCall = nullptr;
		return ESP_FAIL;
	}

	SpiModelHost &host = spiMasterModel.hosts[static_cast<size_t>(handle->host)];
	if (host.acquiring == handle) {
		// The real driver refuses to remove a device that still owns the bus lock; the model records the misuse and clears it.
		spiMasterModel.removedWhileAcquired = true;
		host.acquiring = nullptr;
	}

	handle->completed.clear();
	handle->inUse = false;
	return ESP_OK;
}


inline esp_err_t spi_bus_get_max_transaction_len(spi_host_device_t host_id, size_t *max_bytes) {
	if (host_id >= SPI_HOST_MAX || max_bytes == nullptr || !spiMasterModel.hosts[static_cast<size_t>(host_id)].initialized) {
		return ESP_ERR_INVALID_ARG;
	}

	*max_bytes = spiMasterModel.hosts[static_cast<size_t>(host_id)].maxTransactionBytes;
	return ESP_OK;
}


inline esp_err_t spi_device_acquire_bus(spi_device_handle_t device, TickType_t wait) {
	if (device == nullptr || !device->inUse) {
		return ESP_ERR_INVALID_ARG;
	}
	if (wait != portMAX_DELAY) {
		// spi_master.c:1337 accepts only portMAX_DELAY.
		return ESP_ERR_INVALID_ARG;
	}

	SpiModelHost &host = spiMasterModel.hosts[static_cast<size_t>(device->host)];
	if (host.acquiring != nullptr && host.acquiring != device) {
		// The driver blocks until the other device releases; the model refuses instead of blocking.
		return ESP_ERR_INVALID_STATE;
	}

	host.acquiring = device;
	spiMasterModel.acquireCount++;
	// spi_master.c:1334-1365 takes the lock and configures the device; it does not assert CS.
	return ESP_OK;
}


inline void spi_device_release_bus(spi_device_handle_t device) {
	if (device == nullptr || !device->inUse) {
		return;
	}

	SpiModelHost &host = spiMasterModel.hosts[static_cast<size_t>(device->host)];
	if (host.acquiring == device) {
		host.acquiring = nullptr;
	}
	spiMasterModel.releaseCount++;
	// spi_master.c:1368-1396 clears the lock; it does not deassert CS.
}


inline esp_err_t spi_device_queue_trans(spi_device_handle_t handle, spi_transaction_t *trans_desc, TickType_t) {
	if (handle == nullptr || !handle->inUse || trans_desc == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}

	SpiModelHost &host = spiMasterModel.hosts[static_cast<size_t>(handle->host)];
	if ((trans_desc->flags & SPI_TRANS_CS_KEEP_ACTIVE) != 0 && host.acquiring != handle) {
		// spi_master.c:1246-1250 rejects the flag unless this device acquired the bus.
		return ESP_ERR_INVALID_ARG;
	}
	if (handle->config.queue_size > 0 && handle->completed.size() >= static_cast<size_t>(handle->config.queue_size)) {
		// The driver blocks for room in the queue; the model reports a timeout instead of blocking.
		return ESP_ERR_TIMEOUT;
	}

	SpiRunTransaction(handle, trans_desc);
	if (handle->config.post_cb != nullptr) {
		// The driver runs post_cb from the interrupt when the transaction finishes. The model calls it here, in the caller's
		// context, because the host has no interrupt.
		handle->config.post_cb(trans_desc);
	}
	handle->completed.push_back(trans_desc);
	return ESP_OK;
}


inline esp_err_t spi_device_get_trans_result(spi_device_handle_t handle, spi_transaction_t **trans_desc, TickType_t) {
	if (handle == nullptr || !handle->inUse || trans_desc == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}
	if (handle->completed.empty()) {
		// The driver blocks until a transaction finishes; the model runs transactions at queue time, so an empty queue is a
		// timeout.
		return ESP_ERR_TIMEOUT;
	}

	*trans_desc = handle->completed.front();
	handle->completed.erase(handle->completed.begin());
	return ESP_OK;
}


inline esp_err_t spi_device_transmit(spi_device_handle_t handle, spi_transaction_t *trans_desc) {
	esp_err_t result = spi_device_queue_trans(handle, trans_desc, portMAX_DELAY);
	if (result != ESP_OK) {
		return result;
	}

	spi_transaction_t *finished = nullptr;
	result = spi_device_get_trans_result(handle, &finished, portMAX_DELAY);
	if (result != ESP_OK) {
		return result;
	}
	if (finished != trans_desc) {
		// The driver asserts that a synchronous transmit returns its own descriptor; the model reports the ordering mistake.
		return ESP_ERR_INVALID_STATE;
	}
	return ESP_OK;
}


inline esp_err_t spi_device_polling_start(spi_device_handle_t handle, spi_transaction_t *trans_desc, TickType_t ticks_to_wait) {
	if (handle == nullptr || !handle->inUse || trans_desc == nullptr) {
		return ESP_ERR_INVALID_ARG;
	}
	if (ticks_to_wait != portMAX_DELAY) {
		// spi_master.c:1401 accepts only portMAX_DELAY.
		return ESP_ERR_INVALID_ARG;
	}

	SpiModelHost &host = spiMasterModel.hosts[static_cast<size_t>(handle->host)];
	if ((trans_desc->flags & SPI_TRANS_CS_KEEP_ACTIVE) != 0 && host.acquiring != handle) {
		// spi_master.c:1418-1424 rejects the flag unless this device acquired the bus.
		return ESP_ERR_INVALID_ARG;
	}

	SpiRunTransaction(handle, trans_desc);
	host.pollingTransaction = trans_desc;
	return ESP_OK;
}


inline esp_err_t spi_device_polling_end(spi_device_handle_t handle, TickType_t) {
	if (handle == nullptr || !handle->inUse) {
		return ESP_ERR_INVALID_ARG;
	}

	SpiModelHost &host = spiMasterModel.hosts[static_cast<size_t>(handle->host)];
	spi_transaction_t *trans = host.pollingTransaction;
	host.pollingTransaction = nullptr;
	if (trans != nullptr && handle->config.post_cb != nullptr) {
		// spi_master.c:1476 calls spi_post_trans, which runs post_cb, when a polling transaction ends.
		handle->config.post_cb(trans);
	}
	return ESP_OK;
}


inline esp_err_t spi_device_polling_transmit(spi_device_handle_t handle, spi_transaction_t *trans_desc) {
	esp_err_t result = spi_device_polling_start(handle, trans_desc, portMAX_DELAY);
	if (result != ESP_OK) {
		return result;
	}
	return spi_device_polling_end(handle, portMAX_DELAY);
}
