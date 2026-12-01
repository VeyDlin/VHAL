#pragma once
#include "IClimateControl.h"
#include <Utilities/Math/NumberRange.h>
#include <Utilities/Math/PID/Controller.h>


template <RealType Type = float>
class PidClimateControl: public IClimateControl<Type> {
	using Base = IClimateControl<Type>;
	using typename Base::WorkMode;
	using typename Base::ControlMode;
	using Base::timeStep;
	using Base::workMode;
	using Base::controlMode;
	using Base::holdTemperature;
	using Base::waitHold;
	using Base::NotifyHold;

public:
	using Base::onUpdateState;
	using Base::onHold;

    static constexpr Type temperatureTolerance = Type(0.5f);


private:
	// The modules of the loop are fixed here; the coefficients, the limits and the stabilization band are set at run time.
	using Pid = PID::Controller<+[] {
		return PID::Builder<Type>()
			.Proportional(1.0f)
			.Integral(0.1f)
			.Derivative(0.05f)
			.OutputLimits(-1.0f, 1.0f)
			.IntegratorLimits(-0.5f, 0.5f)
			.Settled(-0.5f, 0.5f, 0.0f)
			.VariableRate();
	}>;


    Pid pidController;
    bool stabilizationEnabled = false;  // When true, the stabilization event is the only trigger for onHold


public:
    // Sets the three gains, or none: the three are checked first, and the first refusal is returned without any gain being set.
    ResultStatus SetPidCoefficients(Type p, Type i, Type d) {
        ResultStatus status = pidController.CheckProportional(p);
        if (status != ResultStatus::ok) {
            return status;
        }
        status = pidController.CheckIntegral(i);
        if (status != ResultStatus::ok) {
            return status;
        }
        status = pidController.CheckDerivative(d);
        if (status != ResultStatus::ok) {
            return status;
        }
        status = pidController.SetProportional(p);
        if (status != ResultStatus::ok) {
            return status;
        }
        status = pidController.SetIntegral(i);
        if (status != ResultStatus::ok) {
            return status;
        }
        return pidController.SetDerivative(d);
    }


    void SetOutputLimits(Type min, Type max) {
        pidController.SetOutputLimits(min, max);
    }


    void SetIntegratorLimit(bool enable, Type limit) {
        // A disabled limit is the largest value of the number type, so the limit does not act.
        Type bound = enable ? limit : RealFrom<Type>(NumberRange<Type>::maxAbs);
        pidController.SetIntegratorLimits(-bound, bound);
    }


    void SetStabilizationDetection(Type errorTolerance, uint32 timeMs) {
        stabilizationEnabled = true;
        pidController.SetSettledBand(-errorTolerance, errorTolerance, Type(static_cast<int>(timeMs)) / Type(1000));
        pidController.SetSettledHandler(Pid::Handler::template Bind<PidClimateControl, &PidClimateControl::OnStabilized>(this));
    }


    virtual void Execute() override {
        while(true) {
            this->Sleep(timeStep);

            if(onUpdateState == nullptr || workMode != WorkMode::Auto) {
                continue;
            }

            Type currentTemp = onUpdateState(Type(0));

            pidController.SetReference(holdTemperature);
            // A period that has no frequency (zero, or longer than a second) is not a rate: the PID keeps its previous output and this
            // step is skipped, since a rate of zero is refused.
            std::chrono::milliseconds::rep periodMs = timeStep.count();
            uint32 frequency = (periodMs > 0 && periodMs <= 1000) ? static_cast<uint32>(1000 / periodMs) : 0;
            if (frequency > 0) {
                pidController.SetSamplingFrequency(frequency);
                pidController.SetFeedback(currentTemp).Resolve();
            }

            Type pidOutput = pidController.Get();
            Type controlOutput = ApplyControlMode(pidOutput);

            if (controlOutput != Type(0)) {
                onUpdateState(controlOutput);
            }

            OnHold(currentTemp);
        }
    }


private:
    void OnStabilized(Pid&) {
        if (!waitHold) {
            NotifyHold();
        }
    }


    Type ApplyControlMode(Type pidOutput) {
        using std::max;
        using std::min;
        switch (controlMode) {
            case ControlMode::Heating:
                return max(Type(0), pidOutput);

            case ControlMode::Cooling:
                return min(Type(0), pidOutput);

            case ControlMode::HeatingCooling:
                return pidOutput;
        }

        return Type(0);
    }


    void OnHold(Type currentTemp) {
        if(!waitHold) {
            return;
        }

        bool wasWaitingHold = waitHold;

        using std::abs;
        switch (controlMode) {
            case ControlMode::Heating:
                waitHold = currentTemp < (holdTemperature - temperatureTolerance);
                break;

            case ControlMode::Cooling:
                waitHold = currentTemp > (holdTemperature + temperatureTolerance);
                break;

            case ControlMode::HeatingCooling:
                waitHold = (abs(currentTemp - holdTemperature) > temperatureTolerance);
                break;
        }

        // With stabilization detection enabled, the stabilization callback is the single trigger.
        if (wasWaitingHold && !waitHold && !stabilizationEnabled) {
            NotifyHold();
        }
    }
};
