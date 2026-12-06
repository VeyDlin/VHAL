#pragma once
#include <Adapter/DACAdapter.h>


using ADAC = class DACAdapterESP;


class DACAdapterESP : public DACAdapter<void> {
protected:
	dac_oneshot_handle_t dacHandle = nullptr;
	dac_channel_t channel;


public:
	DACAdapterESP() = default;

	DACAdapterESP(dac_channel_t dacChannel)
		: channel(dacChannel) { }

	~DACAdapterESP() {
		if (peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}


	void IrqHandler() override { }


	// Deletes the oneshot channel. The driver returns an error and keeps the handle when the delete fails, so a second call
	// deletes it.
	ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		if (dacHandle) {
			if (dac_oneshot_del_channel(dacHandle) != ESP_OK) {
				return ResultStatus::error;
			}
			dacHandle = nullptr;
		}

		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}


	ResultStatus Write(uint16 val) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}
		if (!dacHandle) {
			return ResultStatus::error;
		}
		if (dac_oneshot_output_voltage(dacHandle, static_cast<uint8>(val & 0xFF)) != ESP_OK) {
			return ResultStatus::error;
		}
		return ResultStatus::ok;
	}


	ResultStatus Enable() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}
		if (dacHandle) {
			return ResultStatus::ok;
		}
		return Initialization();
	}


	ResultStatus Disable() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}
		if (dacHandle) {
			dac_oneshot_del_channel(dacHandle);
			dacHandle = nullptr;
		}
		return ResultStatus::ok;
	}


	void EnableDMARequest() override { }
	void DisableDMARequest() override { }
	void EnableTrigger() override { }
	void DisableTrigger() override { }


	ResultStatus WriteContinuous(uint16 *, uint32) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}
		return ResultStatus::notSupported;
	}

	ResultStatus StopDMA() override {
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

		if (dacHandle) {
			if (dac_oneshot_del_channel(dacHandle) != ESP_OK) {
				return ResultStatus::error;
			}
			dacHandle = nullptr;
		}

		dac_oneshot_config_t config = {};
		config.chan_id = channel;

		if (dac_oneshot_new_channel(&config, &dacHandle) != ESP_OK) {
			return ResultStatus::error;
		}

		return AfterInitialization();
	}


	uint32 GetDataRegisterAddress() override {
		return 0;
	}
};
