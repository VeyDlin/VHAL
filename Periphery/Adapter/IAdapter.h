#pragma once
#include <System/System.h>
#include <Adapter/Utilities/IOption.h>
#include <initializer_list>
#include <functional>
#include <cassert>


class IAdapter {
public:
	std::function<ResultStatus()> afterPeripheryInitialization;
	std::function<ResultStatus()> beforePeripheryInitialization;
	std::function<ResultStatus()> afterPeripheryDeinitialization;
	std::function<ResultStatus()> beforePeripheryDeinitialization;

public:
	virtual ~IAdapter() = default;


	// Turns the peripheral off. A port's override follows this contract:
	// 1. it calls BeforeDeinitialization() first, and returns its status when that is not ok;
	// 2. it turns off what the adapter alone owns, never a clock, reset or interrupt line that other users share;
	// 3. it calls AfterDeinitialization() last;
	// 4. after a successful call, every operation of the adapter returns noInit until the next successful SetParameters().
	// The default returns notSupported, so a port that has not done its part says so.
	inline virtual ResultStatus Deinitialization() {
		return ResultStatus::notSupported;
	}

protected:
	virtual ResultStatus Initialization() = 0;


	inline virtual ResultStatus AfterInitialization() {
		if(afterPeripheryInitialization != nullptr) {
			return afterPeripheryInitialization();
		}

		return ResultStatus::ok;
	}


	inline virtual ResultStatus BeforeInitialization() {
		if(beforePeripheryInitialization != nullptr) {
			return beforePeripheryInitialization();
		}

		return ResultStatus::ok;
	}


	inline virtual ResultStatus AfterDeinitialization() {
		if(afterPeripheryDeinitialization != nullptr) {
			return afterPeripheryDeinitialization();
		}

		return ResultStatus::ok;
	}


	inline virtual ResultStatus BeforeDeinitialization() {
		if(beforePeripheryDeinitialization != nullptr) {
			return beforePeripheryDeinitialization();
		}

		return ResultStatus::ok;
	}
};
