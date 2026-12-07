#pragma once
#define VHAL_RTOS
#include <VHAL.h>
#include <chrono>
#include <Utilities/Callback/Function.h>
#include <Utilities/Math/IQMath/IQ.h>



template <RealType Type = float>
class IClimateControl: public Thread<128> {
public:
	enum class WorkMode { Manual, Auto, Disable };
	enum class ControlMode { Heating, Cooling, HeatingCooling };


protected:
	WorkMode workMode = WorkMode::Disable;
	ControlMode controlMode = ControlMode::HeatingCooling;

	Type holdTemperature = 0;

	std::chrono::milliseconds timeStep = 1s;

	bool waitHold = true;
	// onHold has fired for the current hold target; a new target re-arms it
	bool holdReported = false;


public:
	Callback::Function<Type(Type dirty)> onUpdateState;
	Callback::Function<void()> onHold;


public:
	void Start() {
		RTOS::CreateThread(*this);
	}


	void SetHoldTemperature(Type temperature) {
		if (temperature == holdTemperature) {
			return;
		}
		holdTemperature = temperature;
		waitHold = true;
		holdReported = false;
	}


	Type GetHoldTemperature() {
		return holdTemperature;
	}


	void SetWorkMode(WorkMode mode) {
		workMode = mode;
	}


	WorkMode GetWorkMode() {
		return workMode;
	}


	void SetControlMode(ControlMode mode) {
		controlMode = mode;
	}


	ControlMode GetControlMode() {
		return controlMode;
	}


	void SetTimeStep(std::chrono::milliseconds timeStep) {
		this->timeStep = timeStep;
	}


	std::chrono::milliseconds GetTimeStep() {
		return timeStep;
	}


	void SetManualDirty(Type dirty) {
		if(workMode == WorkMode::Manual && onUpdateState != nullptr) {
			onUpdateState(dirty);
		}
	}


	void SetManualHold() {
		if(workMode == WorkMode::Manual && onHold != nullptr && waitHold) {
			waitHold = false;
			NotifyHold();
		}
	}


protected:
	// Fires onHold at most once per hold target
	void NotifyHold() {
		if (holdReported || !onHold) {
			return;
		}
		holdReported = true;
		onHold();
	}
};
