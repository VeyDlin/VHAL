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

public:
	virtual ~IAdapter() = default;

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
};
