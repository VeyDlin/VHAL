#pragma once
#include <VHAL.h>
#include <Adapter/UartAdapter.h>
#include <Adapter/SpiAdapter.h>
#include <Adapter/I2cAdapter.h>
#include <Adapter/DmaAdapter.h>
#include <Adapter/AdcAdapter.h>
#include <cstdint>


// Fake UART, SPI and I2C ports for the host tests of the bus widths and spans, and for the refusals in BuilderErrors. Each
// byte-level call records the byte count it received, so a test can check how many bytes went out.


struct FakeUartHandle {
	uint32 unused = 0;
};


class FakeUart: public UartAdapter<FakeUartHandle> {
public:
	uint32 writeCalls = 0;
	uint32 readCalls = 0;
	uint32 lastSize = 0;
	uint8 lastFirstByte = 0;


public:
	FakeUart() = default;


	uint32 Timeout() const {
		return timeout;
	}


	void IrqHandler() override { }
	void AbortReceive() override { }
	void AbortTransmit() override { }


protected:
	ResultStatus Initialization() override {
		return ResultStatus::ok;
	}


	ResultStatus WriteByteArray(uint8 *buffer, uint32 size) override {
		writeCalls++;
		lastSize = size;
		if (size > 0) {
			lastFirstByte = buffer[0];
		}
		return ResultStatus::ok;
	}


	ResultStatus ReadByteArray(uint8 *, uint32 size) override {
		readCalls++;
		lastSize = size;
		return ResultStatus::ok;
	}


	ResultStatus WriteByteArrayAsync(uint8 *, uint32 size) override {
		writeCalls++;
		lastSize = size;
		return ResultStatus::ok;
	}


	ResultStatus ReadByteArrayAsync(uint8 *, uint32 size) override {
		readCalls++;
		lastSize = size;
		return ResultStatus::ok;
	}
};


struct FakeSpiHandle {
	uint32 unused = 0;
};


class FakeSpi: public SpiAdapter<FakeSpiHandle> {
public:
	uint32 writeCalls = 0;
	uint32 readCalls = 0;
	uint32 lastSize = 0;


public:
	FakeSpi() = default;


	uint32 Timeout() const {
		return timeout;
	}


	void IrqHandler() override { }
	void AbortReceive() override { }
	void AbortTransmit() override { }


protected:
	ResultStatus Initialization() override {
		return ResultStatus::ok;
	}


	uint32 CalculatePrescaler() override {
		return 1;
	}


	ResultStatus WriteByteArray(uint8 *, uint32 size) override {
		writeCalls++;
		lastSize = size;
		return ResultStatus::ok;
	}


	ResultStatus ReadByteArray(uint8 *, uint32 size) override {
		readCalls++;
		lastSize = size;
		return ResultStatus::ok;
	}


	ResultStatus WriteReadByteArray(uint8 *, uint8 *, uint32 size) override {
		lastSize = size;
		return ResultStatus::ok;
	}


	ResultStatus WriteByteArrayAsync(uint8 *, uint32 size) override {
		writeCalls++;
		lastSize = size;
		return ResultStatus::ok;
	}


	ResultStatus ReadByteArrayAsync(uint8 *, uint32 size) override {
		readCalls++;
		lastSize = size;
		return ResultStatus::ok;
	}


	ResultStatus WriteReadByteArrayAsync(uint8 *, uint8 *, uint32 size) override {
		lastSize = size;
		return ResultStatus::ok;
	}
};


struct FakeI2cHandle {
	uint32 unused = 0;
};


class FakeI2c: public I2cAdapter<FakeI2cHandle> {
public:
	uint32 writeCalls = 0;
	uint32 readCalls = 0;
	uint8 lastDevice = 0;
	uint16 lastAddress = 0;
	uint8 lastAddressSize = 0;
	uint32 lastDataSize = 0;


public:
	FakeI2c() = default;


	uint32 Timeout() const {
		return timeout;
	}


	ResultStatus CheckDevice(uint8, uint16) override {
		return ResultStatus::ok;
	}


	ResultStatus CheckDeviceAsync(uint8, uint16) override {
		return ResultStatus::ok;
	}


	Result<uint8> Scan(uint8 *, uint8) override {
		return static_cast<uint8>(0);
	}


	Result<uint8> ScanAsync(uint8 *, uint8) override {
		return static_cast<uint8>(0);
	}


	void IrqEventHandler() override { }
	void IrqErrorHandler() override { }


protected:
	ResultStatus Initialization() override {
		return ResultStatus::ok;
	}


	ResultStatus WriteByteArray(uint8 device, uint16 address, uint8 addressSize, uint8 *, uint32 dataSize) override {
		Record(device, address, addressSize, dataSize);
		writeCalls++;
		return ResultStatus::ok;
	}


	ResultStatus ReadByteArray(uint8 device, uint16 address, uint8 addressSize, uint8 *, uint32 dataSize) override {
		Record(device, address, addressSize, dataSize);
		readCalls++;
		return ResultStatus::ok;
	}


	ResultStatus WriteByteArrayAsync(uint8 device, uint16 address, uint8 addressSize, uint8 *, uint32 dataSize) override {
		Record(device, address, addressSize, dataSize);
		writeCalls++;
		return ResultStatus::ok;
	}


	ResultStatus ReadByteArrayAsync(uint8 device, uint16 address, uint8 addressSize, uint8 *, uint32 dataSize) override {
		Record(device, address, addressSize, dataSize);
		readCalls++;
		return ResultStatus::ok;
	}


private:
	void Record(uint8 device, uint16 address, uint8 addressSize, uint32 dataSize) {
		lastDevice = device;
		lastAddress = address;
		lastAddressSize = addressSize;
		lastDataSize = dataSize;
	}
};


struct FakeDmaHandle {
	uint32 unused = 0;
};


class FakeDma: public DmaAdapter<FakeDmaHandle> {
public:
	uint32 startCalls = 0;
	uint32 lastSize = 0;


public:
	FakeDma(FakeDmaHandle *handle, uint32 channel): DmaAdapter(handle, channel) { }


	void IrqHandler() override { }


	ResultStatus GetStatus() override {
		return ResultStatus::ok;
	}


	ResultStatus Stop() override {
		return ResultStatus::ok;
	}


protected:
	ResultStatus Initialization() override {
		return ResultStatus::ok;
	}


	ResultStatus StartTransfer(const uint8 *, uint8 *, uint32 size) override {
		startCalls++;
		lastSize = size;
		return ResultStatus::ok;
	}
};


struct FakeAdcHandle {
	uint32 unused = 0;
};


class FakeAdc: public AdcAdapter<FakeAdcHandle> {
public:
	uint32 readCalls = 0;
	uint32 lastSize = 0;


public:
	FakeAdc() = default;


	uint32 Timeout() const {
		return timeout;
	}


	ResultStatus Calibration() override {
		return ResultStatus::ok;
	}


	void IrqHandler() override { }


	void AbortRegular() override { }
	void AbortInjected() override { }
	void AbortWatchDog() override { }
	void AbortSampling() override { }
	void AbortConfigurationReady() override { }


protected:
	ResultStatus Initialization() override {
		return ResultStatus::ok;
	}


	ResultStatus RegularInitialization(uint8) override {
		return ResultStatus::ok;
	}


	ResultStatus InjectedInitialization(uint8) override {
		return ResultStatus::ok;
	}


	ResultStatus ReadByteArray(uint8 *, uint16 size) override {
		readCalls++;
		lastSize = size;
		return ResultStatus::ok;
	}


	ResultStatus ReadByteArrayAsync(uint8 *, uint16 size) override {
		readCalls++;
		lastSize = size;
		return ResultStatus::ok;
	}


	Result<uint32> SetRegularChannel(const RegularChannel &, uint8) override {
		return static_cast<uint32>(0);
	}


	Result<uint32> SetInjectedChannel(const InjecteChannel &, uint8) override {
		return static_cast<uint32>(0);
	}
};
