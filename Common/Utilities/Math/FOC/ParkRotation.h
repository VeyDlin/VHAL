#pragma once
#include <Utilities/Math/FOC/TurnTrig.h>
#include <Utilities/Math/IQMath/IQ.h>


// The one rotation of the field oriented blocks. The forward Park transformation of (alpha, beta) at the electrical angle theta
// (turns) gives d = alpha cos theta + beta sin theta and q = beta cos theta - alpha sin theta; the inverse is the same rotation with
// the sine negated, alpha = d cos theta - q sin theta and beta = d sin theta + q cos theta. Every Park of the library (the
// ParkTransformation class, the modulators' stationary voltages and the current loop) goes through RotateBySinCos, so the
// arithmetic is written once. The sine and cosine come from TurnTrig: for a float they are those of Math/Trig.h, and the LibraryTrig
// option takes the library.
//
// Range: each output is a sum of two products, so it reaches twice an input. An IQ<Q> input must be below 2^(30 - Q) in magnitude
// (16384 at Q16, 64 at Q24), so that the sum stays inside the range of the type. The IQ sum is formed from the wide products and
// saturates once, at the end; the float sum is the plain one.
namespace FOC {


// (x, y) rotated by the angle with the given sine and cosine: outX = x cos + y sin, outY = y cos - x sin.
template<RealType T>
constexpr void RotateBySinCos(T x, T y, T sinAngle, T cosAngle, T& outX, T& outY) {
	if constexpr (IQType<T>) {
		outX = T::FromWide(x.WideMultiply(cosAngle) + y.WideMultiply(sinAngle));
		outY = T::FromWide(y.WideMultiply(cosAngle) - x.WideMultiply(sinAngle));
	} else {
		outX = (x * cosAngle) + (y * sinAngle);
		outY = (y * cosAngle) - (x * sinAngle);
	}
}


// The forward Park transformation: (alpha, beta) at theta (turns) to (d, q).
template<RealType T, bool LibraryTrig = false>
inline void ForwardPark(T alpha, T beta, T theta, T& d, T& q) {
	T sinTheta = TurnTrig::Sin<T, LibraryTrig>(theta);
	T cosTheta = TurnTrig::Cos<T, LibraryTrig>(theta);
	RotateBySinCos<T>(alpha, beta, sinTheta, cosTheta, d, q);
}


// The inverse Park transformation: (d, q) at theta (turns) to (alpha, beta). The same rotation with the sine negated.
template<RealType T, bool LibraryTrig = false>
inline void InversePark(T d, T q, T theta, T& alpha, T& beta) {
	T sinTheta = TurnTrig::Sin<T, LibraryTrig>(theta);
	T cosTheta = TurnTrig::Cos<T, LibraryTrig>(theta);
	RotateBySinCos<T>(d, q, -sinTheta, cosTheta, alpha, beta);
}


}
