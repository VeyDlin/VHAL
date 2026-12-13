#pragma once
#include <array>
#include <Protocols/Usb/Class/Dfu/UsbDfuProtocol.h>
#include <Protocols/Usb/Device/UsbFunction.h>
#include <System/System.h>
#include <Utilities/Time/Ticks.h>
#include <Utilities/Callback/Delegate.h>


// The run-time function of a DFU device: the interface a running application exposes so a host can ask it to restart into its
// DFU loader (DFU 1.1 section 5). It answers DFU_DETACH, DFU_GETSTATUS and DFU_GETSTATE, and nothing else.
//
// DFU_DETACH moves the state to appDetach and starts the detach timer. The timer is wTimeout, or wDetachTimeOut when wTimeout is 0
// or larger than it. The detach delegate is called from Process(), in thread context, with the bitWillDetach bit of the descriptor.
// The application then either restarts its device into the loader (no WillDetach: the host's USB reset comes next and the loader
// enumerates in DFU mode), or restarts the device itself when WillDetach is set. The restart is an MCU reset: UsbDevice::Stop() and
// Start() present the same run-time descriptors again.
//
// A reset that comes inside the timer keeps the request: the delegate is called from the next Process(), even when that runs after
// the timer. Without a reset inside the timer, Process() returns the state to appIdle and the delegate is not called, as the
// specification asks; the application is not restarted for a host that did not follow up.
//
// Interrupt context: OnControlRequest and OnBusReset. Thread context: Process() and the delegate. The detach state is set in the
// interrupt and read in Process() inside a short critical section.
class DfuRuntimeFunction : public UsbFunction {
public:
	// The application's reaction to DFU_DETACH: restart into the loader, or detach itself when willDetach is true.
	using DetachDelegate = Callback::Delegate<void(bool willDetach)>;


private:
	DetachDelegate detachDelegate;
	UsbDfuFunctional functional;
	DfuState state = DfuState::appIdle;
	uint64 detachDeadline = 0;
	bool detachRequested = false;
	std::array<uint8, 6> statusResponse{};
	std::array<uint8, 1> stateResponse{};


public:
	// The layout of the run-time interface (UsbFunctionLayout from the fluent builder).
	explicit DfuRuntimeFunction(const UsbFunctionLayout& layout)
		: UsbFunction(layout),
		  functional(ParseUsbDfuFunctional(layout.descriptors)) {
	}


	// Set before the device starts: the delegate is not guarded against a call that is already running.
	void SetDetachDelegate(DetachDelegate delegate) {
		detachDelegate = delegate;
	}


	DfuState GetState() const {
		return state;
	}


	ResultStatus OnConfigured(UsbDeviceContext&) override {
		if (!functional.found) {
			return ResultStatus::invalidParameter;
		}

		state = DfuState::appIdle;
		detachRequested = false;
		return ResultStatus::ok;
	}


	// The host reset that answers DFU_DETACH. Inside the timer the request stays pending, so Process() still calls the delegate when it
	// runs late. After the timer the request is dropped, as the device has already gone back to appIdle.
	void OnBusReset() override {
		if (state == DfuState::appDetach && !WillDetach() && Ticks::Reached(System::GetMs(), detachDeadline)) {
			detachRequested = false;
		}

		state = DfuState::appIdle;
	}


	ResultStatus OnControlRequest(const UsbSetupPacket& setup, UsbDeviceContext& context) override {
		if (setup.type != UsbRequestType::Class) {
			return ResultStatus::notSupported;
		}

		if (setup.request == static_cast<uint8>(DfuRequest::Detach)) {
			return HandleDetach(setup);
		}

		// A failed answer is returned as the request's result, so the core stalls the request instead of completing it without data.
		if (setup.request == static_cast<uint8>(DfuRequest::GetStatus) && setup.direction == UsbDirection::In) {
			statusResponse = MakeUsbDfuStatusResponse(DfuStatus::OK, 0, state);
			return context.ControlSendData(statusResponse);
		}

		if (setup.request == static_cast<uint8>(DfuRequest::GetState) && setup.direction == UsbDirection::In) {
			stateResponse[0] = static_cast<uint8>(state);
			return context.ControlSendData(stateResponse);
		}

		return ResultStatus::notSupported;
	}


	// Deferred work: delivers a detach request to the application and ends the detach timer when it runs out.
	void Process(UsbDeviceContext&) override {
		bool willDetach = WillDetach();
		bool requested = false;
		bool expired = false;

		System::CriticalSection(true);
		requested = detachRequested;
		detachRequested = false;
		if (state == DfuState::appDetach && !willDetach && Ticks::Reached(System::GetMs(), detachDeadline)) {
			state = DfuState::appIdle;
			expired = true;
		}

		System::CriticalSection(false);

		if (requested && !expired && detachDelegate) {
			detachDelegate(willDetach);
		}
	}


private:
	bool WillDetach() const {
		return (functional.attributes & DfuAttributeWillDetach) != 0;
	}


	// DFU_DETACH is an OUT request without data. It is answered only in appIdle: in appDetach a second detach is a stall. wTimeout 0
	// asks for the descriptor's timeout, as does a wTimeout above it.
	ResultStatus HandleDetach(const UsbSetupPacket& setup) {
		if (setup.direction != UsbDirection::Out || setup.length != 0 || state != DfuState::appIdle) {
			return ResultStatus::notSupported;
		}

		uint16 wait = (setup.value == 0 || setup.value > functional.detachTimeoutMs) ? functional.detachTimeoutMs : setup.value;
		state = DfuState::appDetach;
		detachDeadline = System::GetMs() + wait;
		detachRequested = true;
		return ResultStatus::ok;
	}
};
