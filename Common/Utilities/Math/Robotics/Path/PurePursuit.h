#pragma once
#include <Utilities/Math/Robotics/Path/Path.h>
#include <Utilities/Math/Robotics/Pose.h>
#include <Utilities/Math/Trig.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <concepts>
#include <cstddef>
#include <numbers>
#include <span>


// Pure pursuit path following (Coulter 1992, CMU-RI-TR-92-01, as restated in Snider 2009, CMU-RI-TR-09-08, section 2.2): the vehicle's
// rear axle is steered on the arc that reaches the lookahead point of the path, at the distance Ld from the axle. With the lookahead
// point's offset e in the vehicle frame (positive to the left), the curvature is kappa = 2 e / Ld^2 (Snider eq. 4), and with a wheelbase
// L the steering angle is delta = atan(L kappa) (Snider eq. 3). The steering is positive to the left, in turns (W4).
//
// Without a wheelbase the output is the curvature (1/m). With AdaptiveLookahead the distance is Ld = clamp(gain v, minimum, maximum) for
// the speed v in m/s (Snider section 2.2.1, the gain and limits as its k v with its 3 m and 25 m limits). The pose is the rear axle's.
//
// Track refuses a path that is not valid (IsPath) and, with AdaptiveLookahead, a negative speed; a refusal keeps the previous steering.
// It returns ok when the lookahead point is on a segment. When the path ends inside the lookahead distance, the last point is the target,
// the steering is computed toward it, and the status is outOfRange. The search for the lookahead point starts at the segment of the last
// projection (PathCursor); Reset sets it back to the first segment.
//
// Usage: the builder selects the lookahead form and the output, and the class is selected by the builder (Make returns the builder).
//
//   using Follow = Robotics::PurePursuit<+[] {
//       return Robotics::PurePursuitBuilder<float>().AdaptiveLookahead(0.8f, 0.3f, 2.0f).Wheelbase(2.5f);
//   }>;


namespace Robotics {


// The configuration of the pure pursuit. The number type is float or double. One of Lookahead and AdaptiveLookahead is required; the
// Wheelbase is optional and selects the steering angle output.
template<std::floating_point T>
class PurePursuitBuilder {
public:
	using Real = T;


private:
	T lookaheadValue{};
	T gainValue{};
	T minimumValue{};
	T maximumValue{};
	T wheelbaseValue{};
	bool hasLookahead = false;
	bool hasAdaptive = false;
	bool hasWheelbase = false;


public:
	// A fixed lookahead distance in metres.
	constexpr PurePursuitBuilder& Lookahead(T distance) {
		lookaheadValue = distance;
		hasLookahead = true;
		return *this;
	}


	// The lookahead distance is gain times the speed, limited to [minimum, maximum] metres.
	constexpr PurePursuitBuilder& AdaptiveLookahead(T gain, T minimum, T maximum) {
		gainValue = gain;
		minimumValue = minimum;
		maximumValue = maximum;
		hasAdaptive = true;
		return *this;
	}


	// The distance between the rear and front axles, in metres. The output is then the steering angle in turns.
	constexpr PurePursuitBuilder& Wheelbase(T length) {
		wheelbaseValue = length;
		hasWheelbase = true;
		return *this;
	}


	constexpr bool HasLookahead() const {
		return hasLookahead;
	}


	constexpr bool HasAdaptiveLookahead() const {
		return hasAdaptive;
	}


	constexpr bool HasWheelbase() const {
		return hasWheelbase;
	}


	constexpr T LookaheadValue() const {
		return lookaheadValue;
	}


	constexpr T GainValue() const {
		return gainValue;
	}


	constexpr T MinimumValue() const {
		return minimumValue;
	}


	constexpr T MaximumValue() const {
		return maximumValue;
	}


	constexpr T WheelbaseValue() const {
		return wheelbaseValue;
	}
};


// The pure pursuit of a configuration. SetLookahead exists only for the fixed lookahead.
template<auto Make>
class PurePursuit {
public:
	using Config = decltype(Make());
	using Real = typename Config::Real;


private:
	static constexpr Config config = Make();
	static constexpr bool adaptive = config.HasAdaptiveLookahead();
	static constexpr bool wheeled = config.HasWheelbase();

	static_assert(config.HasLookahead() != config.HasAdaptiveLookahead(), "PurePursuit: one of Lookahead and AdaptiveLookahead is required");
	static_assert(!config.HasLookahead() || config.LookaheadValue() > Real(0), "PurePursuit: the lookahead distance must be positive");
	static_assert(!config.HasAdaptiveLookahead() || (config.GainValue() > Real(0) && config.MinimumValue() > Real(0)),
		"PurePursuit: AdaptiveLookahead needs a positive gain and a positive minimum");
	static_assert(!config.HasAdaptiveLookahead() || config.MaximumValue() >= config.MinimumValue(),
		"PurePursuit: the maximum lookahead must not be below the minimum");
	static_assert(!config.HasWheelbase() || config.WheelbaseValue() > Real(0), "PurePursuit: the wheelbase must be positive");

	PathCursor<Real> cursor{};
	Real lookahead = config.LookaheadValue();
	Real steeringValue{};


public:
	// Sets the search for the lookahead point back to the first segment (a new path, or a restart).
	void Reset() {
		cursor.Reset();
	}


	// The steering of the last Track: the curvature without a wheelbase, the steering angle in turns with one.
	Real Steering() const {
		return steeringValue;
	}


	// Sets the fixed lookahead distance (metres). A distance that is not positive is refused and the previous one is kept.
	ResultStatus SetLookahead(Real distance) requires(!adaptive) {
		if (!(distance > Real(0))) {
			return ResultStatus::invalidParameter;
		}

		lookahead = distance;
		return ResultStatus::ok;
	}


	// Computes the steering from the path and the rear axle's pose. The speed (m/s) is used by the adaptive lookahead only.
	ResultStatus Track(std::span<const Point<Real>> path, PlanarPose<Real> pose, [[maybe_unused]] Real speed) {
		if (!IsPath(path)) {
			return ResultStatus::invalidParameter;
		}

		if constexpr (adaptive) {
			if (!(speed >= Real(0))) {
				return ResultStatus::invalidParameter;
			}

			lookahead = std::clamp(config.GainValue() * speed, config.MinimumValue(), config.MaximumValue());
		}

		const Point<Real> rear{pose.x, pose.y};
		cursor.Project(path, rear);

		Point<Real> target{};
		const bool found = cursor.Lookahead(path, rear, lookahead, target);

		const Real radians = Real(2) * std::numbers::pi_v<Real> * pose.theta;
		const Real cosine = Cos(radians);
		const Real sine = Sin(radians);
		const Real dx = target.x - rear.x;
		const Real dy = target.y - rear.y;
		const Real lateral = -sine * dx + cosine * dy;
		const Real curvature = Real(2) * lateral / (lookahead * lookahead);

		if constexpr (wheeled) {
			const Real steeringRadians = Atan2(config.WheelbaseValue() * curvature, Real(1));
			steeringValue = steeringRadians / (Real(2) * std::numbers::pi_v<Real>);
		} else {
			steeringValue = curvature;
		}

		return found ? ResultStatus::ok : ResultStatus::outOfRange;
	}
};


}
