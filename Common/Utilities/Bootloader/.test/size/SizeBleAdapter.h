#pragma once
#include "SizeLink.h"
#include <Adapter/BLEAdapter.h>
#include <Utilities/Callback/Function.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>

// The BLE adapter of the BLE size programs: the virtuals of BLEAdapter with nothing behind them, so the BLE link of the bootloader is in the
// program. Notify keeps the value of the characteristic in the output buffer, as the packet link does, so the write is not folded away.
// Nothing is connected: the programs measure the code, not a radio.
class SizeBleAdapter : public BLEAdapter {
public:
	ResultStatus Stop() override {
		return ResultStatus::ok;
	}


	ResultStatus StartAdvertising(const AdvertisingConfig& config) override {
		static_cast<void>(config);
		return ResultStatus::ok;
	}


	ResultStatus StopAdvertising() override {
		return ResultStatus::ok;
	}


	ResultStatus Notify(Characteristic& characteristic) override {
		if (!SizeWriteOutput(std::span<const uint8>(characteristic.GetValue(), characteristic.GetLength()))) {
			return ResultStatus::outOfRange;
		}

		return ResultStatus::ok;
	}


	ResultStatus Disconnect(ConnectionHandle connection) override {
		static_cast<void>(connection);
		return ResultStatus::ok;
	}


	Result<int8> GetRssi(ConnectionHandle connection) override {
		static_cast<void>(connection);
		return static_cast<int8>(0);
	}


	Result<uint16> GetMtu(ConnectionHandle connection) override {
		static_cast<void>(connection);
		return static_cast<uint16>(23);
	}


	Result<Address> GetAddress() override {
		return Address{};
	}


	Result<Address> GetPeerAddress(ConnectionHandle connection) override {
		static_cast<void>(connection);
		return Address{};
	}


	ResultStatus StartScan(const ScanConfig& config, Callback::Function<void(const ScanResult& result)> onResult) override {
		static_cast<void>(config);
		static_cast<void>(onResult);
		return ResultStatus::ok;
	}


	ResultStatus StopScan() override {
		return ResultStatus::ok;
	}


	ResultStatus SetTxPower(int8 dBm) override {
		static_cast<void>(dBm);
		return ResultStatus::ok;
	}


protected:
	ResultStatus Initialization() override {
		return ResultStatus::ok;
	}
};
