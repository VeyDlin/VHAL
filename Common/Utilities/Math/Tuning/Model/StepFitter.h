#pragma once
#include <VHAL.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Math/ConstexprMath.h>
#include <Utilities/Math/Filter/LowPassFilter.h>
#include <Utilities/Math/Tuning/Model/Fopdt.h>
#include <array>
#include <cmath>
#include <concepts>
#include <type_traits>


namespace Tuning {


namespace Detail {


// The time constants of the grid in samples: cell i is (i + 1) Samples / (2 Count), so the grid runs from Samples / (2 Count) to Samples / 2.
template<std::floating_point T, uint32 Count, uint32 Samples>
constexpr std::array<T, Count> GridTimeConstants() {
	std::array<T, Count> result{};
	for (uint32 index = 0; index < Count; index = index + 1) {
		result[index] = static_cast<T>(index + 1) * static_cast<T>(Samples) / static_cast<T>(2 * Count);
	}
	return result;
}


// The pole of the sampled first-order response of each grid time constant, exp(-1 / tau), at compile time.
template<std::floating_point T, uint32 Count, uint32 Samples>
constexpr std::array<T, Count> GridPoles() {
	const std::array<T, Count> taus = GridTimeConstants<T, Count, Samples>();
	std::array<T, Count> result{};
	for (uint32 index = 0; index < Count; index = index + 1) {
		result[index] = ConstexprMath::Exponential<T>(-T(1) / taus[index]);
	}
	return result;
}


}


// The configuration of a least-squares step fit. Step is the size of the step (one when not given). Samples is the record length. Grid
// gives the time constants and the dead times of the search. Filter is the cut-off of the noise filter in front of the record, in hertz,
// and it needs the sample rate, given by FixedRate. The filter has the time constant 1 / cut-off, as Filter/LowPassFilter.h takes it.
//
//   using Fit = Tuning::StepFitter<+[] {
//       return Tuning::StepFitterBuilder<float>().FixedRate(1000).Filter(20.0f).Samples(200).Grid(16, 16);
//   }>;
template<std::floating_point T>
class StepFitterBuilder {
public:
	using Real = T;


private:
	T stepValue = T(1);
	T cutoffValue = T(0);
	uint32 rateValue = 0;
	bool stepGiven = false;
	uint32 samplesValue = 0;
	uint32 tauCellsValue = 0;
	uint32 deadCellsValue = 0;
	bool hasSamples = false;
	bool hasGrid = false;
	bool hasFilter = false;
	bool hasRate = false;
	bool stepRepeated = false;
	bool samplesRepeated = false;
	bool gridRepeated = false;
	bool filterRepeated = false;
	bool rateRepeated = false;


public:
	// The size of the step, in the unit of the output divided by the unit of the input. A step is one when it is not given.
	constexpr StepFitterBuilder& Step(T size) {
		stepRepeated = stepRepeated || stepGiven;
		stepValue = size;
		stepGiven = true;
		return *this;
	}


	// The number of samples of the record, from the instant of the step.
	constexpr StepFitterBuilder& Samples(uint32 count) {
		samplesRepeated = samplesRepeated || hasSamples;
		samplesValue = count;
		hasSamples = true;
		return *this;
	}


	// The number of the grid's time constants and the number of its dead times.
	constexpr StepFitterBuilder& Grid(uint32 tauCells, uint32 deadCells) {
		gridRepeated = gridRepeated || hasGrid;
		tauCellsValue = tauCells;
		deadCellsValue = deadCells;
		hasGrid = true;
		return *this;
	}


	// The cut-off of the noise filter in hertz. The fit's model passes the same filter.
	constexpr StepFitterBuilder& Filter(T cutoff) {
		filterRepeated = filterRepeated || hasFilter;
		cutoffValue = cutoff;
		hasFilter = true;
		return *this;
	}


	// The sample rate in hertz, the rate of the ticks.
	constexpr StepFitterBuilder& FixedRate(uint32 hertz) {
		rateRepeated = rateRepeated || hasRate;
		rateValue = hertz;
		hasRate = true;
		return *this;
	}


	constexpr bool HasSamples() const {
		return hasSamples;
	}


	constexpr bool HasGrid() const {
		return hasGrid;
	}


	constexpr bool HasFilter() const {
		return hasFilter;
	}


	constexpr bool HasFixedRate() const {
		return hasRate;
	}


	constexpr bool StepGiven() const {
		return stepGiven;
	}


	constexpr bool StepRepeated() const {
		return stepRepeated;
	}


	constexpr bool SamplesRepeated() const {
		return samplesRepeated;
	}


	constexpr bool GridRepeated() const {
		return gridRepeated;
	}


	constexpr bool FilterRepeated() const {
		return filterRepeated;
	}


	constexpr bool FixedRateRepeated() const {
		return rateRepeated;
	}


	constexpr T StepValue() const {
		return stepValue;
	}


	constexpr T CutoffValue() const {
		return cutoffValue;
	}


	constexpr uint32 RateValue() const {
		return rateValue;
	}


	constexpr uint32 SamplesValue() const {
		return samplesValue;
	}


	constexpr uint32 TauCellsValue() const {
		return tauCellsValue;
	}


	constexpr uint32 DeadCellsValue() const {
		return deadCellsValue;
	}
};


template<typename Builder>
concept StepFitterBuilderType = requires {
	typename Builder::Real;
} && std::floating_point<typename Builder::Real> && std::same_as<Builder, StepFitterBuilder<typename Builder::Real>>;


// The state of a fit: collecting the record, evaluating the grid one cell per tick, done with a model, or invalid. An invalid fit has a
// NaN sample, or a best cell whose gain is not positive (a step down with a response that rises, for one).
enum class StepFitState {
	collecting,
	fitting,
	done,
	invalid
};


// The least-squares fit of a FOPDT model to a step response, as a non-blocking stepper. The record is collected sample by sample, each
// passed through the noise filter. Then each tick evaluates one cell of the grid: the model's unit response is the sampled first-order
// response with the dead time in whole samples, through the same filter, and the gain is the least-squares gain K = sum(y g) / (u sum(g^2)).
// The cell with the largest sum(y g)^2 / sum(g^2) has the least residual. The time constant and the dead time of the grid are in samples.
//
// The model's poles are computed at compile time per grid cell, and the filter's coefficients too, so a tick costs one pass over the
// record and no trigonometric or exponential call. The coefficients are those of Filter/LowPassFilter.h (backward Euler, the time constant
// 1 / cut-off in samples times the rate); the test checks the fit against that class.
//
// The dead times of the grid are whole samples: j Samples / (2 deadCells) rounded to the nearest sample, for j from 0 to deadCells - 1.
// With one dead cell the grid holds the dead time zero only. The model is returned in seconds over the FixedRate, which every fit needs,
// so its time constant and dead time go to the rules without a conversion.
template<auto Make>
requires StepFitterBuilderType<decltype(Make())>
class StepFitter {
public:
	using Real = typename decltype(Make())::Real;


private:
	static constexpr decltype(Make()) config = Make();
	static constexpr bool hasSamples = config.HasSamples();
	static constexpr bool hasGrid = config.HasGrid();
	static constexpr bool hasFilter = config.HasFilter();
	static constexpr bool hasRate = config.HasFixedRate();
	static constexpr Real stepLimit = config.StepValue();
	static constexpr Real cutoffLimit = config.CutoffValue();
	static constexpr uint32 sampleCount = config.SamplesValue();
	static constexpr uint32 tauCount = config.TauCellsValue();
	static constexpr uint32 deadCount = config.DeadCellsValue();

	static_assert(hasSamples, "StepFitter: give Samples");
	static_assert(hasGrid, "StepFitter: give Grid");
	static_assert(!config.StepRepeated(), "StepFitter: give Step once");
	static_assert(!config.SamplesRepeated(), "StepFitter: give Samples once");
	static_assert(!config.GridRepeated(), "StepFitter: give Grid once");
	static_assert(!config.FilterRepeated(), "StepFitter: give Filter once");
	static_assert(hasRate, "StepFitter: give a FixedRate");
	static_assert(!config.FixedRateRepeated(), "StepFitter: give FixedRate once");
	static_assert(!config.StepGiven() || (std::isfinite(stepLimit) && stepLimit != Real(0)),
		"StepFitter: the step must be finite and not zero");
	static_assert(!hasSamples || (sampleCount >= 8 && sampleCount <= 4096), "StepFitter: Samples must be from 8 to 4096");
	static_assert(!hasGrid || (tauCount >= 2 && tauCount <= 64), "StepFitter: the grid needs from two to 64 time constants");
	static_assert(!hasGrid || (deadCount >= 1 && deadCount <= 64), "StepFitter: the grid needs from one to 64 dead times");
	static_assert(!hasGrid || !hasSamples || sampleCount >= 2 * deadCount,
		"StepFitter: Samples must be at least twice the dead-time count, so the dead times are whole samples");
	static_assert(!hasFilter || hasRate, "StepFitter: Filter needs FixedRate");
	static_assert(!hasRate || config.RateValue() > 0, "StepFitter: FixedRate must be positive");
	static_assert(!hasFilter || (std::isfinite(cutoffLimit) && cutoffLimit > Real(0)), "StepFitter: the cut-off must be positive");
	static_assert(!hasFilter || !hasRate || cutoffLimit < static_cast<Real>(config.RateValue()) / Real(2),
		"StepFitter: the cut-off must be below half the sample rate");

	static constexpr Real rateLimit = hasRate ? static_cast<Real>(config.RateValue()) : Real(1);
	static constexpr uint32 cellCount = tauCount * deadCount;
	static constexpr uint32 storageCount = sampleCount > 0 ? sampleCount : 1;
	static constexpr Real filterTimeConstant = hasFilter && hasRate
		? static_cast<Real>(config.RateValue()) / cutoffLimit
		: Real(0);
	static constexpr Real filterPole = LowPassFilter<Real>::PoleOf(filterTimeConstant);
	static constexpr Real filterGain = LowPassFilter<Real>::GainOf(filterTimeConstant);
	static constexpr std::array<Real, tauCount> tauTable = Detail::GridTimeConstants<Real, tauCount, sampleCount>();
	static constexpr std::array<Real, tauCount> poleTable = Detail::GridPoles<Real, tauCount, sampleCount>();

	Real record[storageCount]{};
	Real filterState = Real(0);
	uint32 recorded = 0;
	uint32 cellIndex = 0;
	StepFitState state = StepFitState::collecting;
	Real bestScore = Real(-1);
	Real bestCross = Real(0);
	Real bestEnergy = Real(1);
	Real bestTau = Real(0);
	Real bestDead = Real(0);
	Real gainValue = Real(0);
	Real timeConstantValue = Real(0);
	Real deadTimeValue = Real(0);


public:
	constexpr StepFitter() = default;


	// One output sample, in order, from the instant of the step, relative to the baseline. The samples after the record are not used; the
	// grid is evaluated one cell per call. A NaN makes the state invalid.
	StepFitState Step(Real output) {
		if (state == StepFitState::done || state == StepFitState::invalid) {
			return state;
		}

		if (!std::isfinite(output)) {
			state = StepFitState::invalid;
			return state;
		}

		if (state == StepFitState::collecting) {
			filterState = filterPole * filterState + filterGain * output;
			record[recorded] = filterState;
			recorded = recorded + 1;
			if (recorded == sampleCount) {
				state = StepFitState::fitting;
				cellIndex = 0;
			}
			return state;
		}

		EvaluateCell();
		cellIndex = cellIndex + 1;
		if (cellIndex == cellCount) {
			Finish();
		}
		return state;
	}


	StepFitState State() const {
		return state;
	}


	// The model of a done fit: the gain, and the time constant and the dead time in seconds over the FixedRate. The state must be done.
	Fopdt<Real> Model() const {
		SystemAssert(state == StepFitState::done);
		return Fopdt<Real>(gainValue, timeConstantValue / rateLimit, deadTimeValue / rateLimit);
	}


private:
	// The unit response of the grid cell at the current index through the filter, and its sums with the record.
	void EvaluateCell() {
		const uint32 tauIndex = cellIndex / deadCount;
		const uint32 deadIndex = cellIndex - tauIndex * deadCount;
		// The dead time j Samples / (2 deadCells) rounded to the nearest whole sample: floor((j S + D) / (2 D)) for D dead cells.
		const uint32 dead = (deadIndex * sampleCount + deadCount) / (2 * deadCount);
		const Real pole = poleTable[tauIndex];

		Real power = Real(1);
		Real modelState = Real(0);
		Real cross = Real(0);
		Real energy = Real(0);
		for (uint32 index = 0; index < sampleCount; index = index + 1) {
			Real unit = Real(0);
			if (index >= dead) {
				unit = Real(1) - power;
				power = power * pole;
			}
			modelState = filterPole * modelState + filterGain * unit;
			cross = cross + record[index] * modelState;
			energy = energy + modelState * modelState;
		}

		const Real score = cross * cross / energy;
		if (score > bestScore) {
			bestScore = score;
			bestCross = cross;
			bestEnergy = energy;
			bestTau = tauTable[tauIndex];
			bestDead = static_cast<Real>(dead);
		}
	}


	void Finish() {
		const Real gain = bestCross / (bestEnergy * stepLimit);
		if (!(gain > Real(0))) {
			state = StepFitState::invalid;
			return;
		}

		gainValue = gain;
		timeConstantValue = bestTau;
		deadTimeValue = bestDead;
		state = StepFitState::done;
	}
};


}
