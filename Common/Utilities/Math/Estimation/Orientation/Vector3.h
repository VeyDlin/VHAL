#pragma once
#include <Utilities/Math/Matrix/Matrix.h>
#include <Utilities/Math/SquareRoot.h>


// The three-vector helpers of the orientation filters: a column of three values, its sum, scale, cross product and length. They are
// the operations the correction of Mahony and Madgwick needs, and nothing more.
namespace Estimation {
namespace Vector3 {


template<typename Type>
ColumnVector<3, Type> Make(Type x, Type y, Type z) {
	return ColumnVector<3, Type>{{ x, y, z }};
}


template<typename Type>
ColumnVector<3, Type> Cross(const ColumnVector<3, Type>& a, const ColumnVector<3, Type>& b) {
	return Make<Type>(
		a.elements[1] * b.elements[2] - a.elements[2] * b.elements[1],
		a.elements[2] * b.elements[0] - a.elements[0] * b.elements[2],
		a.elements[0] * b.elements[1] - a.elements[1] * b.elements[0]);
}


template<typename Type>
ColumnVector<3, Type> Add(const ColumnVector<3, Type>& a, const ColumnVector<3, Type>& b) {
	return Make<Type>(a.elements[0] + b.elements[0], a.elements[1] + b.elements[1], a.elements[2] + b.elements[2]);
}


template<typename Type>
ColumnVector<3, Type> Scale(const ColumnVector<3, Type>& a, Type factor) {
	return Make<Type>(a.elements[0] * factor, a.elements[1] * factor, a.elements[2] * factor);
}


template<typename Type>
Type Length(const ColumnVector<3, Type>& a) {
	return SquareRoot<Type>(a.elements[0] * a.elements[0] + a.elements[1] * a.elements[1] + a.elements[2] * a.elements[2]);
}


}
}
