#include <Utilities/Math/PID/PidController.h>
#include "PidGolden.h"
#include <VhalCheck.h>
#include <cmath>
#include <cstdio>


// Host test of the golden sequences: the class before the PID modules, run on the inputs of PidGolden::Wave, must reproduce the outputs,
// the last errors and the event counts recorded in PidGolden.h. The parameters of each case are the ones of the capture program. This
// test passes by construction when the capture is right; once the new controller replaces the old class, it checks the new controller.


namespace {


struct Case {
	float kp;
	float ki;
	float kd;
	float outMin;
	float outMax;
	bool inversion;
	bool integratorLimit;
	float integratorMin;
	float integratorMax;
	bool roll;
	float rollMin;
	float rollMax;
	bool deadZone;
	bool deadZoneThrough;
	float deadZoneStart;
	float deadZoneEnd;
	bool filter;
	float filterN;
	bool frozen;
	bool zeroFrequency;
	bool stabilized;
	float feedbackLow;
	float feedbackHigh;
	float referenceLow;
	float referenceHigh;
	int feedbackSalt;
	int referenceSalt;
};


// Tolerance of the replay: the recorded values round-trip through nine significant digits, so the replay is exact up to float rounding.
constexpr float Tolerance = 1e-6f;


int eventFires = 0;


void OnStabilized(PidController<float>& self) {
	(void)self;
	eventFires++;
}


struct Sequences {
	float output[PidGolden::steps];
	float error[PidGolden::steps];
	int fires[PidGolden::steps];
};


Sequences RunCase(const Case& c) {
	PidController<float>::Output out;
	out.max = c.outMax;
	out.min = c.outMin;
	out.inversion = c.inversion;

	PidController<float> pid({ c.kp, c.ki, c.kd }, out);

	if (c.integratorLimit) {
		PidController<float>::IntegratorLimit limit;
		limit.enable = true;
		limit.min = c.integratorMin;
		limit.max = c.integratorMax;
		pid.SetIntegratorLimit(limit);
	}

	if (c.roll) {
		PidController<float>::Roll roll;
		roll.enable = true;
		roll.minInput = c.rollMin;
		roll.maxInput = c.rollMax;
		pid.SetRoll(roll);
	}

	if (c.deadZone) {
		PidController<float>::RollDeadZone zone;
		zone.enable = true;
		zone.throughConnection = c.deadZoneThrough;
		zone.start = c.deadZoneStart;
		zone.end = c.deadZoneEnd;
		pid.SetRollDeadZone(zone);
	}

	if (c.filter) {
		PidController<float>::Filter filter;
		filter.enable = true;
		filter.backSaturation = 0.0f;
		filter.derivative = c.filterN;
		pid.SetFilter(filter);
	}

	if (c.stabilized) {
		PidController<float>::StabilizedEvent event;
		event.enable = true;
		event.errorMin = -0.1f;
		event.errorMax = 0.1f;
		event.timeMs = 50;
		event.onStabilized = &OnStabilized;
		pid.SetStabilizedEvent(event);
	}

	Sequences result;
	eventFires = 0;
	int firesBefore = 0;

	for (int k = 0; k < PidGolden::steps; ++k) {
		uint32 frequency = 1000;
		if (c.zeroFrequency && k % 7 == 3) {
			frequency = 0;
		}

		float feedback = PidGolden::Wave(k, c.feedbackSalt, c.feedbackLow, c.feedbackHigh);
		float reference = PidGolden::Wave(k, c.referenceSalt, c.referenceLow, c.referenceHigh);

		pid.SetFeedback(feedback, frequency);
		pid.SetReference(reference);

		if (c.frozen) {
			pid.SetFrozen(k >= 100 && k < 150);
		}

		pid.Resolve();

		result.output[k] = pid.Get();
		result.error[k] = pid.GetLastError();
		result.fires[k] = eventFires - firesBefore;
		firesBefore = eventFires;
	}

	return result;
}


void CheckSequence(const float* actual, const float* expected, const char* name) {
	for (int k = 0; k < PidGolden::steps; ++k) {
		bool near = std::fabs(actual[k] - expected[k]) <= Tolerance;
		VHAL_CHECK(near);
		if (!near) {
			std::fprintf(stderr, "%s differs at step %d: %.9g, expected %.9g\n", name, k, static_cast<double>(actual[k]),
				static_cast<double>(expected[k]));
			return;
		}
	}
}


void CheckCase(const Case& c, const float* output, const float* error, const char* name) {
	Sequences result = RunCase(c);
	CheckSequence(result.output, output, name);
	CheckSequence(result.error, error, name);
}


void CheckPi() {
	Case c = { 1.5f, 2.0f, 0.0f, -10.0f, 10.0f, false, false, 0, 0, false, 0, 0, false, false, 0, 0, false, 0, false, false, false,
		-5.0f, 5.0f, -5.0f, 5.0f, 1, 2 };
	CheckCase(c, PidGolden::piOutput, PidGolden::piError, "pi");
}


void CheckPid() {
	Case c = { 2.0f, 1.0f, 0.05f, -50.0f, 50.0f, false, false, 0, 0, false, 0, 0, false, false, 0, 0, false, 0, false, false, false,
		-5.0f, 5.0f, -5.0f, 5.0f, 3, 4 };
	CheckCase(c, PidGolden::pidOutput, PidGolden::pidError, "pid");
}


void CheckIntegratorLimit() {
	Case c = { 0.5f, 3.0f, 0.0f, -100.0f, 100.0f, false, true, -0.5f, 0.5f, false, 0, 0, false, false, 0, 0, false, 0, false, false, false,
		-2.0f, 2.0f, -2.0f, 2.0f, 5, 6 };
	CheckCase(c, PidGolden::integrator_limitOutput, PidGolden::integrator_limitError, "integrator_limit");
}


void CheckRoll() {
	Case c = { 1.0f, 0.2f, 0.0f, -180.0f, 180.0f, false, false, 0, 0, true, 0.0f, 360.0f, false, false, 0, 0, false, 0, false, false,
		false, 0.0f, 360.0f, 0.0f, 360.0f, 7, 8 };
	CheckCase(c, PidGolden::rollOutput, PidGolden::rollError, "roll");
}


void CheckRollDeadZone() {
	Case c = { 1.0f, 0.2f, 0.0f, -180.0f, 180.0f, false, false, 0, 0, true, 10.0f, 370.0f, true, false, 85.0f, 95.0f, false, 0, false,
		false, false, 10.0f, 370.0f, 10.0f, 370.0f, 9, 10 };
	CheckCase(c, PidGolden::roll_dead_zoneOutput, PidGolden::roll_dead_zoneError, "roll_dead_zone");
}


void CheckRollDeadZoneThrough() {
	Case c = { 1.0f, 0.2f, 0.0f, -180.0f, 180.0f, false, false, 0, 0, true, 10.0f, 370.0f, true, true, 85.0f, 95.0f, false, 0, false,
		false, false, 10.0f, 370.0f, 10.0f, 370.0f, 11, 12 };
	CheckCase(c, PidGolden::roll_dead_zone_throughOutput, PidGolden::roll_dead_zone_throughError, "roll_dead_zone_through");
}


void CheckInverted() {
	Case c = { 1.0f, 0.5f, 0.0f, -10.0f, 10.0f, true, false, 0, 0, false, 0, 0, false, false, 0, 0, false, 0, false, false, false,
		-5.0f, 5.0f, -5.0f, 5.0f, 13, 14 };
	CheckCase(c, PidGolden::invertedOutput, PidGolden::invertedError, "inverted");
}


void CheckFrozen() {
	Case c = { 1.0f, 1.0f, 0.0f, -10.0f, 10.0f, false, false, 0, 0, false, 0, 0, false, false, 0, 0, false, 0, true, false, false,
		-5.0f, 5.0f, -5.0f, 5.0f, 15, 16 };
	CheckCase(c, PidGolden::frozenOutput, PidGolden::frozenError, "frozen");
}


void CheckZeroFrequency() {
	Case c = { 1.0f, 1.0f, 0.0f, -10.0f, 10.0f, false, false, 0, 0, false, 0, 0, false, false, 0, 0, false, 0, false, true, false,
		-5.0f, 5.0f, -5.0f, 5.0f, 17, 18 };
	CheckCase(c, PidGolden::zero_frequencyOutput, PidGolden::zero_frequencyError, "zero_frequency");
}


void CheckFilter() {
	Case c = { 1.0f, 1.0f, 0.5f, -50.0f, 50.0f, false, false, 0, 0, false, 0, 0, false, false, 0, 0, true, 20.0f, false, false, false,
		-5.0f, 5.0f, -5.0f, 5.0f, 19, 20 };
	CheckCase(c, PidGolden::filterOutput, PidGolden::filterError, "filter");
}


void CheckStabilizedEvent() {
	Case c = { 1.0f, 0.5f, 0.0f, -10.0f, 10.0f, false, false, 0, 0, false, 0, 0, false, false, 0, 0, false, 0, false, false, true,
		-0.05f, 0.05f, -0.2f, 0.2f, 21, 22 };
	Sequences result = RunCase(c);
	CheckSequence(result.output, PidGolden::stabilized_eventOutput, "stabilized_event");
	CheckSequence(result.error, PidGolden::stabilized_eventError, "stabilized_event");
	for (int k = 0; k < PidGolden::steps; ++k) {
		VHAL_CHECK_EQ(result.fires[k], PidGolden::stabilizedFires[k]);
	}
}


}


int main() {
	CheckPi();
	CheckPid();
	CheckIntegratorLimit();
	CheckRoll();
	CheckRollDeadZone();
	CheckRollDeadZoneThrough();
	CheckInverted();
	CheckFrozen();
	CheckZeroFrequency();
	CheckFilter();
	CheckStabilizedEvent();
	return VhalCheck::Finish("TestPidGolden");
}
