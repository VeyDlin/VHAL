#pragma once
#include <System/System.h>
#include <Adapter/Utilities/IOption.h>
#include <Utilities/Callback/Function.h>
#include <concepts>
#include <initializer_list>
#include <cassert>
#include <type_traits>


// The width of a transferred value is its type. A literal such as 0x41 has type int, which is four bytes, so a width given as
// a bare int is refused. Spell the width: uint8{0x41}, a variable of the type, 'A', or Write<int32>(value) for an int32.
template <typename DataType>
concept WidthIsSpelledOut = !std::same_as<DataType, int>;


// An I2C register address is one byte or two. A literal such as 0x75 has type int, so it is refused: write uint8{0x75}.
template <typename AddressType>
concept AddressWidthIsSpelledOut = std::same_as<AddressType, uint8> || std::same_as<AddressType, uint16>;


// The byte counts of the buses are 32-bit. A longer buffer or text is refused with outOfRange and nothing is sent: it is never cut.
inline constexpr uint64 maxUint32Value = 0xFFFFFFFFU;


class IAdapter {
public:
	// notInitialized until the first successful SetParameters(). initialized after one. deinitialized after a successful
	// Deinitialization(), until the next successful SetParameters().
	enum class PeripheryState : uint8 { notInitialized, initialized, deinitialized };

	Callback::Function<ResultStatus()> afterPeripheryInitialization;
	Callback::Function<ResultStatus()> beforePeripheryInitialization;
	Callback::Function<ResultStatus()> afterPeripheryDeinitialization;
	Callback::Function<ResultStatus()> beforePeripheryDeinitialization;

public:
	// Turns the peripheral off. A port's override follows this contract:
	// 1. it calls BeforeDeinitialization() first, and returns its status when that is not ok;
	// 2. it turns off what the adapter alone owns, never a clock, reset or interrupt line that other users share;
	// 3. after its part succeeds, it sets peripheryState to PeripheryState::deinitialized, before AfterDeinitialization() runs;
	// 4. it calls AfterDeinitialization() last. A failing after-hook does not undo step 3: the peripheral is already off;
	// 5. its destructor calls Deinitialization() only when peripheryState is PeripheryState::initialized. A never-initialized
	//    adapter may have no peripheral or instance handle to turn off.
	// After a successful call, every operation that returns a status returns noInit until the next successful SetParameters().
	// The default returns notSupported, so a port that has not done its part says so.
	inline virtual ResultStatus Deinitialization() {
		return ResultStatus::notSupported;
	}

protected:
	PeripheryState peripheryState = PeripheryState::notInitialized;


	// Not deleted through the base: the destructor is protected and non-virtual, so no deleting destructor (and no heap free) is linked
	// into a program that never deletes an adapter through its base. A port's destructor is public.
	~IAdapter() = default;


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
