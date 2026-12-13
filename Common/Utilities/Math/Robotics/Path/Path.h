#pragma once
#include <Utilities/Math/Robotics/Point.h>
#include <Utilities/Math/TurnTrig.h>
#include <algorithm>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <span>


// Lookups on a polyline for the path followers: the path is a span of points in metres, path[0] ... path[n-1] with n >= 2, and the
// segment i joins path[i] and path[i + 1]. A path is valid when every segment has a length: IsPath refuses a repeated point, since a
// segment without a length has no direction.
//
// PathCursor keeps the index of the segment last projected. Project searches the segments from that index forward only, so a path that
// comes back near an earlier part is not taken for it; Reset sets the search back to the first segment. Both lookups use the cursor.
//
// Conventions: the cross-track offset of a projection is the signed distance from the position to the nearest point, positive when the
// path lies to the left of the position (looking along the path). The direction of a segment is its heading in turns, in
// [-1/2, 1/2]. The lookahead point is the point of the path at a given distance from the position, searched forward from the cursor: the
// largest parameter in [0, 1] of the circle's crossings of the first segment that has one.


namespace Robotics {


// The projection of a position on a path: the nearest point, its segment, the signed cross-track offset and the direction of the segment.
template<std::floating_point T>
struct PathProjection {
	PlanePoint<T> point{};
	std::size_t segment{};
	T crossTrack{};
	T direction{};
};


namespace PathDetail {


template<std::floating_point T>
constexpr T SquaredDistance(PlanePoint<T> a, PlanePoint<T> b) {
	const T dx = a.x - b.x;
	const T dy = a.y - b.y;
	return dx * dx + dy * dy;
}


// The point of the segment from a to b nearest to p.
template<std::floating_point T>
PlanePoint<T> NearestOnSegment(PlanePoint<T> a, PlanePoint<T> b, PlanePoint<T> p) {
	const T dx = b.x - a.x;
	const T dy = b.y - a.y;
	const T length2 = dx * dx + dy * dy;
	T t = T(0);
	if (length2 > T(0)) {
		t = std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / length2, T(0), T(1));
	}

	return PlanePoint<T>{a.x + t * dx, a.y + t * dy};
}


}


// True when the path has at least two points and no two consecutive points are equal.
template<std::floating_point T>
bool IsPath(std::span<const PlanePoint<T>> path) {
	if (path.size() < 2) {
		return false;
	}

	for (std::size_t index = 0; index + 1 < path.size(); ++index) {
		if (PathDetail::SquaredDistance(path[index], path[index + 1]) <= T(0)) {
			return false;
		}
	}

	return true;
}


template<std::floating_point T>
class PathCursor {
private:
	std::size_t segment{};


public:
	// Sets the search back to the first segment.
	void Reset() {
		segment = 0;
	}


	// The projection of the position on the path, searched from the cursor forward; the cursor moves to the segment of the projection.
	// The path is valid (IsPath). A cursor past the end of a shorter path is moved to its last segment.
	PathProjection<T> Project(std::span<const PlanePoint<T>> path, PlanePoint<T> position) {
		if (segment + 1 >= path.size()) {
			segment = path.size() - 2;
		}

		std::size_t best = segment;
		PlanePoint<T> bestPoint = PathDetail::NearestOnSegment(path[best], path[best + 1], position);
		T bestDistance2 = PathDetail::SquaredDistance(bestPoint, position);

		for (std::size_t index = segment + 1; index + 1 < path.size(); ++index) {
			const PlanePoint<T> candidate = PathDetail::NearestOnSegment(path[index], path[index + 1], position);
			const T distance2 = PathDetail::SquaredDistance(candidate, position);
			if (distance2 < bestDistance2) {
				best = index;
				bestPoint = candidate;
				bestDistance2 = distance2;
			}
		}

		segment = best;

		const T dx = path[best + 1].x - path[best].x;
		const T dy = path[best + 1].y - path[best].y;
		const T length = std::sqrt(dx * dx + dy * dy);
		const T leftX = -dy / length;
		const T leftY = dx / length;

		PathProjection<T> result{};
		result.point = bestPoint;
		result.segment = best;
		result.crossTrack = (bestPoint.x - position.x) * leftX + (bestPoint.y - position.y) * leftY;
		result.direction = TurnTrig::Atan2<T>(dy, dx);
		return result;
	}


	// The point at the given distance from the position on the path, searched forward from the cursor (after Project). Returns true when
	// a segment from the cursor to the end crosses the circle of that radius. Otherwise the point is the last point of the path, and the
	// result is false.
	bool Lookahead(std::span<const PlanePoint<T>> path, PlanePoint<T> position, T radius, PlanePoint<T>& target) const {
		for (std::size_t index = segment; index + 1 < path.size(); ++index) {
			const T dx = path[index + 1].x - path[index].x;
			const T dy = path[index + 1].y - path[index].y;
			const T fx = path[index].x - position.x;
			const T fy = path[index].y - position.y;
			const T a = dx * dx + dy * dy;
			const T b = T(2) * (fx * dx + fy * dy);
			const T c = fx * fx + fy * fy - radius * radius;
			const T discriminant = b * b - T(4) * a * c;
			if (discriminant < T(0)) {
				continue;
			}

			const T root = std::sqrt(discriminant);
			const T forward = (-b + root) / (T(2) * a);
			const T backward = (-b - root) / (T(2) * a);
			if (forward >= T(0) && forward <= T(1)) {
				target = PlanePoint<T>{path[index].x + forward * dx, path[index].y + forward * dy};
				return true;
			}

			if (backward >= T(0) && backward <= T(1)) {
				target = PlanePoint<T>{path[index].x + backward * dx, path[index].y + backward * dy};
				return true;
			}
		}

		target = path[path.size() - 1];
		return false;
	}


	std::size_t Segment() const {
		return segment;
	}
};


}
