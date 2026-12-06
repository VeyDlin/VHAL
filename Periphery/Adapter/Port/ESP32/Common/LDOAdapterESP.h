#pragma once
#include <Adapter/Port/ESP32/Adapter/LDOAdapter.h>


using ALDO = class LDOAdapterESP;


class LDOAdapterESP : public LDOAdapter {
public:
	struct Flag {
		static inline constexpr FlagOption Adjustable  { 1 << 0 };
		static inline constexpr FlagOption OwnedByHw   { 1 << 1 };
	};


	LDOAdapterESP() = default;

	~LDOAdapterESP() {
		if (peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}


	ResultStatus SetParameters(Parameters val) override {
		parameters = val;
		ResultStatus status = Initialization();
		if (status == ResultStatus::ok) {
			peripheryState = PeripheryState::initialized;
		}

		return status;
	}


	// Drops this adapter's reference to the channel. esp_ldo_release_channel() switches the channel off only when no other user
	// holds it (esp_hw_support/ldo/esp_ldo_regulator.c, esp_ldo_release_channel), so a shared channel stays on for its other users.
	// A failing release returns error with the handle kept.
	ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		status = ReleaseChannel();
		if (status != ResultStatus::ok) {
			return status;
		}

		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}


	ResultStatus Acquire() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return AcquireChannel();
	}


	ResultStatus Release() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return ReleaseChannel();
	}


	ResultStatus SetVoltage(uint32 voltageMv) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}
		if (!handle) {
			return ResultStatus::error;
		}

		parameters.voltageMv = voltageMv;

		if (esp_ldo_channel_adjust_voltage(handle, voltageMv) != ESP_OK) {
			return ResultStatus::error;
		}

		return ResultStatus::ok;
	}


protected:
	esp_ldo_channel_handle_t handle = nullptr;

	ResultStatus Initialization() override {
		auto status = BeforeInitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		if (handle) {
			esp_ldo_release_channel(handle);
			handle = nullptr;
		}

		// AcquireChannel() and not Acquire(): the state is still deinitialized after Deinitialization(), and a SetParameters() that
		// reconfigures the channel must not be refused.
		status = AcquireChannel();
		if (status != ResultStatus::ok) {
			return status;
		}

		return AfterInitialization();
	}


private:
	ResultStatus AcquireChannel() {
		if (handle) {
			return ResultStatus::ok;
		}

		esp_ldo_channel_config_t cfg = {};
		cfg.chan_id = parameters.channelId;
		cfg.voltage_mv = parameters.voltageMv;
		cfg.flags.adjustable = parameters.flags.Has(Flag::Adjustable);
		cfg.flags.owned_by_hw = parameters.flags.Has(Flag::OwnedByHw);

		if (esp_ldo_acquire_channel(&cfg, &handle) != ESP_OK) {
			return ResultStatus::error;
		}

		return ResultStatus::ok;
	}


	ResultStatus ReleaseChannel() {
		if (!handle) {
			return ResultStatus::ok;
		}

		if (esp_ldo_release_channel(handle) != ESP_OK) {
			return ResultStatus::error;
		}

		handle = nullptr;
		return ResultStatus::ok;
	}
};
