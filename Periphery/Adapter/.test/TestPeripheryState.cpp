#include <VHAL.h>
#include <Adapter/AdcAdapter.h>
#include <Adapter/BleAdapter.h>
#include <Adapter/DmaAdapter.h>
#include <Adapter/FlashAdapter.h>
#include <Adapter/I2cAdapter.h>
#include <Adapter/RngAdapter.h>
#include <Adapter/DatagramAdapter.h>
#include <Adapter/SocketAdapter.h>
#include <Adapter/SocketListenerAdapter.h>
#include <Adapter/SpiAdapter.h>
#include <Adapter/TimAdapter.h>
#include <Adapter/UartAdapter.h>
#include <Adapter/WiFiAdapter.h>
#include <cstdio>
#include <span>

// Host tests of the deinitialized state of the contracts that have wrappers. Each contract's fake is a PortLike: its
// Deinitialization() runs the hooks and sets the state the way a port does, and its Initialization() fails while
// gFailInitialization is set. CheckLifecycle() runs the same steps for every contract: a fresh adapter behaves as before,
// a failing SetParameters() keeps the state, Deinitialization() makes the probe return its deinitialized status (noInit,
// or ok for the BLE AddService(), which only changes the table in memory), and a successful
// SetParameters() brings the wrappers back.


namespace {


int failureCount = 0;
bool gFailInitialization = false;

using PeripheryState = IAdapter::PeripheryState;


void ExpectStatus(const char* contract, ResultStatus actual, ResultStatus expected, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestPeripheryState.cpp:%d: %s returned %d, expected %d\n", line, contract, static_cast<int>(actual), static_cast<int>(expected));
	}
}


void ExpectState(const char* contract, PeripheryState actual, PeripheryState expected, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestPeripheryState.cpp:%d: %s state is %d, expected %d\n", line, contract, static_cast<int>(actual), static_cast<int>(expected));
	}
}


// The status of a Result-returning call: its error, or ok.
template<typename Value>
ResultStatus StatusOf(const Result<Value>& result) {
	return result.IsErr() ? result.Error() : ResultStatus::ok;
}


// Does what a port's Deinitialization() does: the before-hook, the port's part, the state, then the after-hook.
template<typename ContractType>
class PortLike : public ContractType {
public:
	ResultStatus Deinitialization() override {
		ResultStatus status = this->BeforeDeinitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		this->peripheryState = PeripheryState::deinitialized;
		return this->AfterDeinitialization();
	}


	PeripheryState State() const {
		return this->peripheryState;
	}
};


// Runs the lifecycle for one contract. probeStatus is what the probe returns while the port works, and deinitializedStatus is
// what it returns after Deinitialization(). A contract that is configured in memory after Deinitialization() passes ok there.
template<typename AdapterType, typename SetParametersFunction, typename ProbeFunction>
void CheckLifecycle(const char* contract, AdapterType& adapter, ResultStatus probeStatus, SetParametersFunction setParameters, ProbeFunction probe, ResultStatus deinitializedStatus = ResultStatus::noInit) {
	// A fresh adapter behaves as before: no refusal, and the state stays notInitialized.
	ExpectState(contract, adapter.State(), PeripheryState::notInitialized, __LINE__);
	ExpectStatus(contract, probe(), probeStatus, __LINE__);

	// A failing SetParameters() on a fresh adapter keeps the state.
	gFailInitialization = true;
	ExpectStatus(contract, setParameters(), ResultStatus::busy, __LINE__);
	gFailInitialization = false;
	ExpectState(contract, adapter.State(), PeripheryState::notInitialized, __LINE__);

	// A successful SetParameters() makes the adapter initialized.
	ExpectStatus(contract, setParameters(), ResultStatus::ok, __LINE__);
	ExpectState(contract, adapter.State(), PeripheryState::initialized, __LINE__);
	ExpectStatus(contract, probe(), probeStatus, __LINE__);

	// Deinitialization() runs the port's part and sets the state; the probe then returns deinitializedStatus.
	ExpectStatus(contract, adapter.Deinitialization(), ResultStatus::ok, __LINE__);
	ExpectState(contract, adapter.State(), PeripheryState::deinitialized, __LINE__);
	ExpectStatus(contract, probe(), deinitializedStatus, __LINE__);

	// A failing SetParameters() on a deinitialized adapter keeps the state.
	gFailInitialization = true;
	ExpectStatus(contract, setParameters(), ResultStatus::busy, __LINE__);
	gFailInitialization = false;
	ExpectState(contract, adapter.State(), PeripheryState::deinitialized, __LINE__);
	ExpectStatus(contract, probe(), deinitializedStatus, __LINE__);

	// SetParameters() brings the wrappers back.
	ExpectStatus(contract, setParameters(), ResultStatus::ok, __LINE__);
	ExpectState(contract, adapter.State(), PeripheryState::initialized, __LINE__);
	ExpectStatus(contract, probe(), probeStatus, __LINE__);
}


class FakeUart : public PortLike<UartAdapter<int>> {
public:
	void IrqHandler() override { }
	void AbortReceive() override { }
	void AbortTransmit() override { }


protected:
	ResultStatus Initialization() override {
		return gFailInitialization ? ResultStatus::busy : ResultStatus::ok;
	}

	ResultStatus WriteByteArray(uint8*, uint32) override {
		return ResultStatus::ok;
	}

	ResultStatus ReadByteArray(uint8*, uint32) override {
		return ResultStatus::ok;
	}

	ResultStatus WriteByteArrayAsync(uint8*, uint32) override {
		return ResultStatus::ok;
	}

	ResultStatus ReadByteArrayAsync(uint8*, uint32) override {
		return ResultStatus::ok;
	}
};


class FakeSocket : public PortLike<SocketAdapter> {
public:
	ResultStatus Open(const char*, uint16) override {
		return ResultStatus::ok;
	}

	ResultStatus Close() override {
		return ResultStatus::ok;
	}

	bool IsOpen() const override {
		return true;
	}

	Result<Ipv4Address> Resolve(const char*) override {
		return Ipv4Address();
	}


protected:
	ResultStatus Initialization() override {
		return gFailInitialization ? ResultStatus::busy : ResultStatus::ok;
	}

	ResultStatus WriteByteArray(const uint8*, uint32) override {
		return ResultStatus::ok;
	}

	Result<uint32> ReadByteArray(uint8*, uint32 size) override {
		return size;
	}
};


// The contract's operations are virtual, so the wrapper checks the state itself, as a port does.
class FakeListener : public PortLike<SocketListenerAdapter> {
public:
	Result<SocketAdapter *> Accept() override {
		if (State() == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return ResultStatus::timeout;
	}

	Result<uint16> GetLocalPort() override {
		if (State() == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return static_cast<uint16>(7);
	}

	ResultStatus Close() override {
		return ResultStatus::ok;
	}


protected:
	ResultStatus Initialization() override {
		return gFailInitialization ? ResultStatus::busy : ResultStatus::ok;
	}
};


// The contract's operations are virtual, so the wrapper checks the state itself, as a port does.
class FakeDatagram : public PortLike<DatagramAdapter> {
public:
	ResultStatus SendTo(const Endpoint&, std::span<const uint8>) override {
		if (State() == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return ResultStatus::ok;
	}

	Result<Datagram> ReceiveFrom(std::span<uint8>) override {
		if (State() == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return ResultStatus::timeout;
	}

	ResultStatus JoinMulticast(Ipv4Address) override {
		if (State() == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return ResultStatus::ok;
	}

	ResultStatus LeaveMulticast(Ipv4Address) override {
		if (State() == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return ResultStatus::ok;
	}

	Result<uint16> GetLocalPort() override {
		if (State() == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return static_cast<uint16>(7);
	}

	ResultStatus Close() override {
		return ResultStatus::ok;
	}


protected:
	ResultStatus Initialization() override {
		return gFailInitialization ? ResultStatus::busy : ResultStatus::ok;
	}
};


class FakeRng : public PortLike<RngAdapter<int>> {
public:
	Result<uint32> Read() override {
		return static_cast<uint32>(7);
	}


protected:
	ResultStatus Initialization() override {
		return gFailInitialization ? ResultStatus::busy : ResultStatus::ok;
	}
};


class FakeDmaAdapter : public PortLike<DmaAdapter<int>> {
public:
	void IrqHandler() override { }

	ResultStatus GetStatus() override {
		return ResultStatus::ok;
	}

	ResultStatus Stop() override {
		return ResultStatus::ok;
	}


protected:
	ResultStatus Initialization() override {
		return gFailInitialization ? ResultStatus::busy : ResultStatus::ok;
	}

	ResultStatus StartTransfer(const uint8*, uint8*, uint32) override {
		return ResultStatus::ok;
	}
};


class FakeI2cAdapter : public PortLike<I2cAdapter<int>> {
public:
	ResultStatus CheckDevice(uint8, uint16) override {
		return ResultStatus::ok;
	}

	ResultStatus CheckDeviceAsync(uint8, uint16) override {
		return ResultStatus::ok;
	}

	Result<uint8> Scan(uint8*, uint8) override {
		return static_cast<uint8>(0);
	}

	Result<uint8> ScanAsync(uint8*, uint8) override {
		return static_cast<uint8>(0);
	}

	void IrqEventHandler() override { }
	void IrqErrorHandler() override { }


protected:
	ResultStatus Initialization() override {
		return gFailInitialization ? ResultStatus::busy : ResultStatus::ok;
	}

	ResultStatus WriteByteArray(uint8, uint16, uint8, uint8*, uint32) override {
		return ResultStatus::ok;
	}

	ResultStatus ReadByteArray(uint8, uint16, uint8, uint8*, uint32) override {
		return ResultStatus::ok;
	}

	ResultStatus WriteByteArrayAsync(uint8, uint16, uint8, uint8*, uint32) override {
		return ResultStatus::ok;
	}

	ResultStatus ReadByteArrayAsync(uint8, uint16, uint8, uint8*, uint32) override {
		return ResultStatus::ok;
	}
};


class FakeSpi : public PortLike<SpiAdapter<int>> {
public:
	void IrqHandler() override { }
	void AbortReceive() override { }
	void AbortTransmit() override { }


protected:
	ResultStatus Initialization() override {
		return gFailInitialization ? ResultStatus::busy : ResultStatus::ok;
	}

	uint32 CalculatePrescaler() override {
		return 1;
	}

	ResultStatus WriteByteArray(uint8*, uint32) override {
		return ResultStatus::ok;
	}

	ResultStatus ReadByteArray(uint8*, uint32) override {
		return ResultStatus::ok;
	}

	ResultStatus WriteReadByteArray(uint8*, uint8*, uint32) override {
		return ResultStatus::ok;
	}

	ResultStatus WriteByteArrayAsync(uint8*, uint32) override {
		return ResultStatus::ok;
	}

	ResultStatus ReadByteArrayAsync(uint8*, uint32) override {
		return ResultStatus::ok;
	}

	ResultStatus WriteReadByteArrayAsync(uint8*, uint8*, uint32) override {
		return ResultStatus::ok;
	}
};


class FakeFlash : public PortLike<FlashAdapter<int>> {
public:
	ResultStatus Unlock(uint32, uint32) override {
		return ResultStatus::ok;
	}

	ResultStatus Lock() override {
		return ResultStatus::ok;
	}

	ResultStatus Read(const uint8*, std::span<uint8>) override {
		return ResultStatus::ok;
	}

	ResultStatus WriteData(uint32*, const void*, size_t) override {
		return ResultStatus::ok;
	}

	ResultStatus Write(uint16*, uint16) override {
		return ResultStatus::ok;
	}

	ResultStatus PageErase(uint8*) override {
		return ResultStatus::ok;
	}

	ResultStatus SectorErase(uint32) override {
		return ResultStatus::ok;
	}

	ResultStatus MassErase() override {
		return ResultStatus::ok;
	}

	ResultStatus GetStatus() override {
		return ResultStatus::ok;
	}

	ResultStatus ClearStatusFlags() override {
		return ResultStatus::ok;
	}

	Result<uint32> ReadOptionBytes() override {
		return static_cast<uint32>(0);
	}

	ResultStatus WriteOptionBytes(uint32) override {
		return ResultStatus::ok;
	}

	bool IsReadProtected() const override {
		return false;
	}

	uint8 GetReadProtectionLevel() const override {
		return 0;
	}

	FlashProtectionLevel GetProtectionLevel() const override {
		return FlashProtectionLevel::Level0;
	}

	ResultStatus SetReadProtectionLevel(FlashProtectionLevel) override {
		return ResultStatus::ok;
	}

	ResultStatus DisableReadProtection() override {
		return ResultStatus::ok;
	}

	ResultStatus UnlockOptionBytes() override {
		return ResultStatus::ok;
	}

	ResultStatus LockOptionBytes() override {
		return ResultStatus::ok;
	}

	bool IsOptionBytesLocked() const override {
		return false;
	}


protected:
	ResultStatus Initialization() override {
		return gFailInitialization ? ResultStatus::busy : ResultStatus::ok;
	}
};


class FakeTim : public PortLike<TimAdapter<int>> {
public:
	void EnableCounter(bool) override { }
	void SetChannelsState(const std::initializer_list<EnableChannelParameters>&) override { }
	void SetDivision(ClockDivisionOption) override { }

	ResultStatus SetPrescaler(uint32) override {
		return ResultStatus::ok;
	}

	void SetPeriod(uint32) override { }
	void SetCompare(ChannelOption, uint32) override { }
	void SetCompareMode(ChannelOption, OutputCompareOption) override { }

	uint32 GetCapture(ChannelOption) override {
		return 0;
	}

	void GenerateUpdateEvent() override { }
	void IrqHandler() override { }

	uint16 GetClockDivision() override {
		return 1;
	}

	uint8 GetChannelIndex(ChannelOption) override {
		return 0;
	}


protected:
	ResultStatus Initialization() override {
		return gFailInitialization ? ResultStatus::busy : ResultStatus::ok;
	}

	ResultStatus OutputCompareInitialization(const std::initializer_list<OutputCompareParameters>&) override {
		return ResultStatus::ok;
	}

	ResultStatus InputCaptureInitialization(const std::initializer_list<InputCaptureParameters>&) override {
		return ResultStatus::ok;
	}

	ResultStatus BreakAndDeadTimeInitialization(const BreakAndDeadTimeParameters&) override {
		return ResultStatus::ok;
	}

	ResultStatus SetInterrupt(InterruptOption, bool) override {
		return ResultStatus::ok;
	}
};


class FakeAdc : public PortLike<AdcAdapter<int>> {
public:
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
		return gFailInitialization ? ResultStatus::busy : ResultStatus::ok;
	}

	ResultStatus RegularInitialization(uint8) override {
		return ResultStatus::ok;
	}

	ResultStatus InjectedInitialization(uint8) override {
		return ResultStatus::ok;
	}

	ResultStatus ReadByteArray(uint8*, uint16) override {
		return ResultStatus::ok;
	}

	ResultStatus ReadByteArrayAsync(uint8*, uint16) override {
		return ResultStatus::ok;
	}

	Result<uint32> SetRegularChannel(const RegularChannel&, uint8) override {
		return static_cast<uint32>(0);
	}

	Result<uint32> SetInjectedChannel(const InjecteChannel&, uint8) override {
		return static_cast<uint32>(0);
	}
};


class FakeBle : public PortLike<BleAdapter> {
public:
	ResultStatus Stop() override {
		return ResultStatus::ok;
	}

	ResultStatus StartAdvertising(const AdvertisingConfig&) override {
		return ResultStatus::ok;
	}

	ResultStatus StopAdvertising() override {
		return ResultStatus::ok;
	}

	ResultStatus Notify(Characteristic&) override {
		return ResultStatus::ok;
	}

	ResultStatus Disconnect(ConnectionHandle) override {
		return ResultStatus::ok;
	}

	Result<int8> GetRssi(ConnectionHandle) override {
		return static_cast<int8>(0);
	}

	Result<uint16> GetMtu(ConnectionHandle) override {
		return static_cast<uint16>(23);
	}

	Result<Address> GetAddress() override {
		return Address();
	}

	Result<Address> GetPeerAddress(ConnectionHandle) override {
		return Address();
	}

	ResultStatus StartScan(const ScanConfig&, Callback::Function<void(const ScanResult& result)>) override {
		return ResultStatus::ok;
	}

	ResultStatus StopScan() override {
		return ResultStatus::ok;
	}

	ResultStatus SetTxPower(int8) override {
		return ResultStatus::ok;
	}


protected:
	ResultStatus Initialization() override {
		return gFailInitialization ? ResultStatus::busy : ResultStatus::ok;
	}
};


class FakeWifi : public PortLike<WiFiAdapter> {
public:
	ResultStatus ConnectAsync(const StationConfig&) override {
		return ResultStatus::notSupported;
	}

	ResultStatus Disconnect() override {
		return ResultStatus::ok;
	}

	Result<uint16> Scan(Callback::Ref<void(const AccessPointInfo& info)>) override {
		return static_cast<uint16>(0);
	}

	ResultStatus StartAccessPoint(const AccessPointConfig&) override {
		return ResultStatus::ok;
	}

	ResultStatus StopAccessPoint() override {
		return ResultStatus::ok;
	}

	ResultStatus Stop() override {
		return ResultStatus::ok;
	}

	Result<int8> GetRssi() override {
		return static_cast<int8>(0);
	}

	Result<MacAddress> GetMacAddress(Interface) override {
		return MacAddress();
	}

	Result<IpInfo> GetIpInfo(Interface) override {
		return IpInfo();
	}

	ResultStatus SetPowerSave(PowerSave) override {
		return ResultStatus::ok;
	}

	ResultStatus SetTxPower(int8) override {
		return ResultStatus::ok;
	}


protected:
	ResultStatus Initialization() override {
		return gFailInitialization ? ResultStatus::busy : ResultStatus::ok;
	}
};


void TestUartLifecycle() {
	FakeUart adapter;
	FakeUart::Parameters parameters;
	CheckLifecycle("UARTAdapter", adapter, ResultStatus::ok,
		[&]() -> ResultStatus { return adapter.SetParameters(parameters); },
		[&]() -> ResultStatus { return adapter.WriteString("x"); }
	);
}


void TestSocketLifecycle() {
	FakeSocket adapter;
	FakeSocket::Parameters parameters;
	CheckLifecycle("SocketAdapter", adapter, ResultStatus::ok,
		[&]() -> ResultStatus { return adapter.SetParameters(parameters); },
		[&]() -> ResultStatus { return adapter.WriteString("x"); }
	);
}


void TestListenerLifecycle() {
	FakeListener adapter;
	FakeListener::Parameters parameters;
	CheckLifecycle("SocketListenerAdapter", adapter, ResultStatus::ok,
		[&]() -> ResultStatus { return adapter.SetParameters(parameters); },
		[&]() -> ResultStatus { return StatusOf(adapter.GetLocalPort()); }
	);
}


void TestDatagramLifecycle() {
	FakeDatagram adapter;
	FakeDatagram::Parameters parameters;
	Endpoint destination;
	CheckLifecycle("DatagramAdapter", adapter, ResultStatus::ok,
		[&]() -> ResultStatus { return adapter.SetParameters(parameters); },
		[&]() -> ResultStatus { return adapter.SendTo(destination, std::span<const uint8>()); }
	);
}


void TestRngLifecycle() {
	FakeRng adapter;
	FakeRng::Parameters parameters;
	CheckLifecycle("RNGAdapter", adapter, ResultStatus::ok,
		[&]() -> ResultStatus { return adapter.SetParameters(parameters); },
		[&]() -> ResultStatus {
			uint8 bytes[4] = {};
			return adapter.Fill(bytes);
		}
	);
}


void TestDmaLifecycle() {
	FakeDmaAdapter adapter;
	FakeDmaAdapter::Parameters parameters;
	CheckLifecycle("DMAAdapter", adapter, ResultStatus::ok,
		[&]() -> ResultStatus { return adapter.SetParameters(parameters); },
		[&]() -> ResultStatus {
			uint8 from = 0;
			uint8 to = 0;
			return adapter.Start(&from, &to, 1);
		}
	);
}


void TestI2cLifecycle() {
	FakeI2cAdapter adapter;
	FakeI2cAdapter::Parameters parameters;
	CheckLifecycle("I2CAdapter", adapter, ResultStatus::ok,
		[&]() -> ResultStatus { return adapter.SetParameters(parameters); },
		[&]() -> ResultStatus { return adapter.Write<uint8, uint8>(0x10, 0x00, 0x55); }
	);
}


void TestSpiLifecycle() {
	FakeSpi adapter;
	FakeSpi::Parameters parameters;
	CheckLifecycle("SPIAdapter", adapter, ResultStatus::ok,
		[&]() -> ResultStatus { return StatusOf(adapter.SetParameters(parameters)); },
		[&]() -> ResultStatus { return adapter.Write<uint8>(0x55); }
	);
}


void TestFlashLifecycle() {
	FakeFlash adapter;
	FakeFlash::Parameters parameters;
	CheckLifecycle("FLASHAdapter", adapter, ResultStatus::ok,
		[&]() -> ResultStatus { return adapter.SetParameters(parameters); },
		[&]() -> ResultStatus { return adapter.StartSectorErase(0); }
	);
}


void TestTimLifecycle() {
	FakeTim adapter;
	FakeTim::Parameters parameters;
	CheckLifecycle("TIMAdapter", adapter, ResultStatus::ok,
		[&]() -> ResultStatus { return adapter.SetParameters(parameters); },
		[&]() -> ResultStatus { return adapter.EnableInterrupt({}); }
	);
}


void TestAdcLifecycle() {
	FakeAdc adapter;
	FakeAdc::Parameters parameters;
	CheckLifecycle("ADCAdapter", adapter, ResultStatus::ok,
		[&]() -> ResultStatus { return adapter.SetParameters(parameters); },
		[&]() -> ResultStatus {
			uint16 buffer[1] = { 0 };
			return adapter.ReadArray(buffer, 1);
		}
	);
}


// The service is kept by the adapter after AddService(), so it must outlive every call.
BleAdapter::Service gBleService{ BleAdapter::Uuid() };


void TestBleLifecycle() {
	FakeBle adapter;
	FakeBle::Parameters parameters;
	CheckLifecycle("BLEAdapter", adapter, ResultStatus::ok,
		[&]() -> ResultStatus { return adapter.SetParameters(parameters); },
		[&]() -> ResultStatus { return adapter.AddService(gBleService); },
		ResultStatus::ok
	);
}


void TestWifiLifecycle() {
	FakeWifi adapter;
	FakeWifi::Parameters parameters;
	WiFiAdapter::StationConfig config;
	CheckLifecycle("WiFiAdapter", adapter, ResultStatus::notSupported,
		[&]() -> ResultStatus { return adapter.SetParameters(parameters); },
		[&]() -> ResultStatus { return adapter.Connect(config); }
	);
}


}


int main() {
	TestUartLifecycle();
	TestSocketLifecycle();
	TestListenerLifecycle();
	TestDatagramLifecycle();
	TestRngLifecycle();
	TestDmaLifecycle();
	TestI2cLifecycle();
	TestSpiLifecycle();
	TestFlashLifecycle();
	TestTimLifecycle();
	TestAdcLifecycle();
	TestBleLifecycle();
	TestWifiLifecycle();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestPeripheryState: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestPeripheryState: all checks passed\n");
	return 0;
}
