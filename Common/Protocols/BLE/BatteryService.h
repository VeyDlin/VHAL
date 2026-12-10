#pragma once
#include <Adapter/BLEAdapter.h>
#include <Protocols/BLE/TypedCharacteristic.h>
#include <algorithm>


// The Battery Service (0x180F) with one characteristic, the Battery Level (0x2A19): a percentage, read and notify. The service is
// registered with Register() before the radio starts, and the object must not move while the table holds it.
class BatteryService {
public:
	static constexpr uint16 serviceUuid = 0x180F;
	static constexpr uint16 levelUuid = 0x2A19;
	static constexpr int32 minimumLevel = 0;
	static constexpr int32 maximumLevel = 100;


private:
	BLEAdapter& ble;
	BLEAdapter::Service service;
	TypedCharacteristic<uint8> level;


public:
	explicit BatteryService(BLEAdapter& adapter)
		: ble(adapter),
		service(BLEAdapter::Uuid(serviceUuid)),
		level(BLEAdapter::Uuid(levelUuid), BLEAdapter::Properties{ .read = true, .notify = true }) {
		service.AddCharacteristic(level);
	}


	ResultStatus Register() {
		return ble.AddService(service);
	}


	// Stores the level, clamped to 0 to 100. A level that changed is notified to the subscribed peers. Before the radio starts there are
	// no peers, so the level is stored and nothing is sent, and the call returns ok.
	ResultStatus SetLevel(int32 percent) {
		uint8 clamped = static_cast<uint8>(std::clamp<int32>(percent, minimumLevel, maximumLevel));
		if (level.Get().ValueOr(0) == clamped) {
			return ResultStatus::ok;
		}

		ResultStatus status = level.Set(clamped);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (!ble.IsStarted()) {
			return ResultStatus::ok;
		}

		return ble.Notify(level);
	}


	// The stored level. The level is read-only for peers, so its length is always one byte and the 0 fallback is never used.
	uint8 GetLevel() const {
		return level.Get().ValueOr(0);
	}
};
