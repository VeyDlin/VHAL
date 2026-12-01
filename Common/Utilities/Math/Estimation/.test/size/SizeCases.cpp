#include <Utilities/DataTypes.h>
#include <Utilities/Math/Estimation/Differentiator/Levant.h>
#include <Utilities/Math/Estimation/Disturbance/Dob.h>
#include <Utilities/Math/Estimation/Kalman/ExtendedKalman.h>
#include <Utilities/Math/Estimation/Orientation/Madgwick.h>
#include <Utilities/Math/Estimation/Orientation/Mahony.h>
#include <Utilities/Math/Estimation/Kalman/KalmanFilter.h>
#include <Utilities/Math/Estimation/Pll/Pll.h>
#include <cstddef>


// One program per case: SIZE_CASE selects the estimator. Every case runs the same loop over the buffer: the sample is converted,
// passed through the case, and its bits are summed. The baseline (case 0) is the loop with the case replaced by the identity, so the
// difference is the case's own code and state. The state is static and so counted as RAM (data plus bss).


#ifndef SIZE_CASE
#error "SIZE_CASE must be defined"
#endif


namespace {


using Sample = float;


Sample FromByte(uint8 value) {
	return static_cast<float>(value) * 0.00390625f;
}


uint64 Bits(Sample value) {
	return static_cast<uint32>(static_cast<int32>(value * 1024.0f));
}


#if SIZE_CASE == 1
using Loop = Estimation::Pll<+[] {
	return Estimation::PllBuilder<float>().Bandwidth(50.0f, 0.707f).FixedRate(10000);
}>;

Loop loop;

void Setup() {
	loop.Reset(0.0f, 0.0f);
}

Sample Process(Sample value) {
	loop.Update(value);
	return loop.Angle();
}
#elif SIZE_CASE == 2
using Loop = Estimation::Pll<+[] {
	return Estimation::PllBuilder<float>().Bandwidth(50.0f, 0.707f).FixedRate(10000).Feedforward();
}>;

volatile float runAcceleration = 1.0f;

Loop loop;

void Setup() {
	loop.Reset(0.0f, 0.0f);
	loop.SetFeedforward(runAcceleration);
}

Sample Process(Sample value) {
	loop.Update(value);
	return loop.Speed();
}
#elif SIZE_CASE == 3
using Observer = Estimation::Dob<+[] {
	return Estimation::DobBuilder<float>().Nominal(10.0f, 100.0f).QFilter(0.001f).FixedRate(10000);
}>;

volatile float runCommand = 0.0f;

Observer observer;

void Setup() {
	observer.Reset();
}

Sample Process(Sample value) {
	return observer.Update(value, runCommand);
}
#elif SIZE_CASE == 4
using Observer = Estimation::Dob<+[] {
	return Estimation::DobBuilder<float>().Nominal(10.0f, 100.0f).QFilter(0.001f, 2).FixedRate(10000);
}>;

volatile float runCommand = 0.0f;

Observer observer;

void Setup() {
	observer.Reset();
}

Sample Process(Sample value) {
	return observer.Update(value, runCommand);
}
#elif SIZE_CASE == 5
using Filter = Estimation::Kalman<+[] {
	return Estimation::KalmanBuilder<float>()
		.Transition(Matrix<2, 2, float>{{1.0f, 0.01f, 0.0f, 1.0f}})
		.Process(Matrix<2, 2, float>{{1e-6f, 0.0f, 0.0f, 1e-4f}})
		.Measurement(Matrix<1, 2, float>{{1.0f, 0.0f}}, 0.01f);
}>;

Filter filter;

void Setup() {
	filter.Reset();
}

Sample Process(Sample value) {
	filter.Predict();
	filter.Update(value);
	return filter.State()(0, 0);
}
#elif SIZE_CASE == 6
using Filter = Estimation::Kalman<+[] {
	return Estimation::KalmanBuilder<float>()
		.Transition(Matrix<2, 2, float>{{1.0f, 0.01f, 0.0f, 1.0f}})
		.Process(Matrix<2, 2, float>{{1e-6f, 0.0f, 0.0f, 1e-4f}})
		.Measurement(Matrix<1, 2, float>{{1.0f, 0.0f}}, 0.01f)
		.Control(Matrix<2, 1, float>{{0.0f, 0.01f}});
}>;

volatile float runCommand = 0.0f;

Filter filter;

void Setup() {
	filter.Reset();
}

Sample Process(Sample value) {
	filter.Predict(ColumnVector<1, float>{{runCommand}});
	filter.Update(value);
	return filter.State()(0, 0);
}
#elif SIZE_CASE == 7
using Filter = Estimation::Kalman<+[] {
	return Estimation::KalmanBuilder<float>()
		.Transition(Matrix<2, 2, float>{{1.0f, 0.01f, 0.0f, 1.0f}})
		.Process(Matrix<2, 2, float>{{1e-6f, 0.0f, 0.0f, 1e-4f}})
		.Measurement(Matrix<1, 2, float>{{1.0f, 0.0f}}, 0.01f)
		.Control(Matrix<2, 1, float>{{0.0f, 0.01f}})
		.JosephForm();
}>;

volatile float runCommand = 0.0f;

Filter filter;

void Setup() {
	filter.Reset();
}

Sample Process(Sample value) {
	filter.Predict(ColumnVector<1, float>{{runCommand}});
	filter.Update(value);
	return filter.State()(0, 0);
}
#elif SIZE_CASE == 8
using Filter = Estimation::Kalman<+[] {
	return Estimation::KalmanBuilder<float>()
		.Transition(Matrix<2, 2, float>{{1.0f, 0.01f, 0.0f, 1.0f}})
		.Process(Matrix<2, 2, float>{{1e-6f, 0.0f, 0.0f, 1e-4f}})
		.Measurement(Matrix<1, 2, float>{{1.0f, 0.0f}}, 0.01f)
		.Control(Matrix<2, 1, float>{{0.0f, 0.01f}})
		.SteadyState();
}>;

volatile float runCommand = 0.0f;

Filter filter;

void Setup() {
	filter.Reset();
}

Sample Process(Sample value) {
	filter.Predict(ColumnVector<1, float>{{runCommand}});
	filter.Update(value);
	return filter.State()(0, 0);
}
#elif SIZE_CASE == 9 || SIZE_CASE == 10
// The model is polynomial, so the probe does not link libm: the nonlinear output is x0 squared, and the transition is linear in x. The
// cost of the case is the filter's, the model's own code is the same for every configuration of the case.
struct SizeModel {
	static ColumnVector<2, float> Transition(const ColumnVector<2, float>& x, const ColumnVector<1, float>& u) {
		return ColumnVector<2, float>{{
			x(0, 0) + 0.01f * x(1, 0),
			x(1, 0) + 0.01f * (u(0, 0) - 0.1f * x(1, 0))
		}};
	}


	static ColumnVector<1, float> Output(const ColumnVector<2, float>& x) {
		return ColumnVector<1, float>{{ x(0, 0) * x(0, 0) }};
	}
};

struct SizeJacobian {
	static Matrix<2, 2, float> Transition(const ColumnVector<2, float>&, const ColumnVector<1, float>&) {
		return Matrix<2, 2, float>{{ 1.0f, 0.01f, 0.0f, 1.0f - 0.001f }};
	}


	static Matrix<1, 2, float> Output(const ColumnVector<2, float>& x) {
		return Matrix<1, 2, float>{{ 2.0f * x(0, 0), 0.0f }};
	}
};

using Filter = Estimation::ExtendedKalman<+[] {
	return Estimation::ExtendedKalmanBuilder<float>()
		.Model<SizeModel>()
		.Jacobian<SizeJacobian>()
		.Process(Matrix<2, 2, float>{{1e-6f, 0.0f, 0.0f, 1e-4f}})
		.Measurement(0.01f)
#if SIZE_CASE == 10
		.JosephForm()
#endif
		;
}>;

volatile float runCommand = 0.0f;

Filter filter;

void Setup() {
	filter.Reset();
}

Sample Process(Sample value) {
	filter.Predict(ColumnVector<1, float>{{runCommand}});
	filter.Update(value);
	return filter.State()(0, 0);
}
#elif SIZE_CASE == 12
using Attitude = Estimation::Mahony<+[] {
	return Estimation::MahonyBuilder<float>().Gains(1.0f, 0.0f);
}>;

Attitude attitude;

void Setup() {
	attitude.Reset(Quaternion<float>{});
}

Sample Process(Sample value) {
	attitude.Update(ColumnVector<3, float>{{ 0.0f, 0.0f, value }}, ColumnVector<3, float>{{ 0.0f, 0.0f, 1.0f }}, 0.001f);
	return attitude.Attitude().w;
}
#elif SIZE_CASE == 13
using Attitude = Estimation::Mahony<+[] {
	return Estimation::MahonyBuilder<float>().Gains(1.0f, 0.3f).GyroBias().Magnetometer();
}>;

Attitude attitude;

void Setup() {
	attitude.Reset(Quaternion<float>{});
}

Sample Process(Sample value) {
	attitude.Update(
		ColumnVector<3, float>{{ 0.0f, 0.0f, value }},
		ColumnVector<3, float>{{ 0.0f, 0.0f, 1.0f }},
		ColumnVector<3, float>{{ 1.0f, 0.0f, value }},
		0.001f);
	return attitude.Attitude().x;
}
#elif SIZE_CASE == 14
using Attitude = Estimation::Madgwick<+[] {
	return Estimation::MadgwickBuilder<float>().Beta(0.1f);
}>;

Attitude attitude;

void Setup() {
	attitude.Reset(Quaternion<float>{});
}

Sample Process(Sample value) {
	attitude.Update(ColumnVector<3, float>{{ 0.0f, 0.0f, value }}, ColumnVector<3, float>{{ 0.0f, 0.0f, 1.0f }}, 0.001f);
	return attitude.Attitude().w;
}
#elif SIZE_CASE == 15
using Attitude = Estimation::Madgwick<+[] {
	return Estimation::MadgwickBuilder<float>().Beta(0.1f).Magnetometer();
}>;

Attitude attitude;

void Setup() {
	attitude.Reset(Quaternion<float>{});
}

Sample Process(Sample value) {
	attitude.Update(
		ColumnVector<3, float>{{ 0.0f, 0.0f, value }},
		ColumnVector<3, float>{{ 0.0f, 0.0f, 1.0f }},
		ColumnVector<3, float>{{ 1.0f, 0.0f, value }},
		0.001f);
	return attitude.Attitude().x;
}
#elif SIZE_CASE == 11
using Differentiator = Estimation::Levant<+[] {
	return Estimation::LevantBuilder<float>().Order1(100.0f).FixedRate(10000);
}>;

Differentiator differentiator;

void Setup() {
}

Sample Process(Sample value) {
	return differentiator.Update(value);
}
#elif SIZE_CASE == 16
using Differentiator = Estimation::Levant<+[] {
	return Estimation::LevantBuilder<float>().Order2(100.0f).FixedRate(10000);
}>;

Differentiator differentiator;

void Setup() {
}

Sample Process(Sample value) {
	return differentiator.Update(value);
}
#elif SIZE_CASE == 17
using Attitude = Estimation::Mahony<+[] {
	return Estimation::MahonyBuilder<float>().Gains(1.0f, 0.3f).GyroBias();
}>;

Attitude attitude;

void Setup() {
	attitude.Reset(Quaternion<float>{});
}

Sample Process(Sample value) {
	attitude.Update(ColumnVector<3, float>{{ 0.0f, 0.0f, value }}, ColumnVector<3, float>{{ 0.0f, 0.0f, 1.0f }}, 0.001f);
	return attitude.Attitude().w;
}
#else
void Setup() {
}

Sample Process(Sample value) {
	return value;
}
#endif


}


uint64 SizeRun(const uint8* data, std::size_t length) {
	Setup();
	uint64 sum = 0;
	for (std::size_t index = 0; index < length; ++index) {
		sum += Bits(Process(FromByte(data[index])));
	}
	return sum;
}
