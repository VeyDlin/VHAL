#include <Utilities/DataTypes.h>
#include <Utilities/Math/Control/StateSpace/StateSpace.h>
#include <cstddef>
#include <cstring>


// The largest configuration in double: the same four-state block as ss4_float.cpp, with double matrices and samples.


namespace {


constexpr Matrix<4, 4, double> a4{{0.9, 0.1, 0.0, 0.0, 0.0, 0.9, 0.1, 0.0, 0.0, 0.0, 0.8, 0.1, 0.0, 0.0, 0.0, 0.8}};
constexpr Matrix<4, 2, double> b4{{0.1, 0.0, 0.0, 0.1, 0.0, 0.1, 0.1, 0.0}};
constexpr Matrix<2, 4, double> c4{{1.0, 0.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0}};
constexpr Matrix<2, 2, double> d4{{0.0, 0.0, 0.0, 0.0}};
constexpr Matrix<2, 4, double> k4{{0.2, 0.1, 0.0, 0.0, 0.0, 0.0, 0.2, 0.1}};
constexpr Matrix<2, 2, double> nbar4{{0.5, 0.0, 0.0, 0.5}};


using Block = Control::StateSpace<+[] {
	return Control::StateSpaceBuilder<double>()
		.System(a4, b4, c4, d4)
		.StateFeedback(k4)
		.Reference(nbar4)
		.FixedRate(1000);
}>;


static Block block;


}


uint64 SizeRun(const uint8* data, std::size_t length) {
	uint64 checksum = 0;
	ColumnVector<4, double> estimate{};
	ColumnVector<2, double> reference{};
	for (std::size_t index = 0; index < length; index++) {
		double sample = static_cast<double>(data[index]) * (1.0 / 255.0);
		estimate(0, 0) = sample;
		reference(0, 0) = sample;
		reference(1, 0) = 1.0 - sample;
		ColumnVector<2, double> command = block.Control(reference, estimate);
		ColumnVector<2, double> output = block.Update(command);
		uint64 first = 0;
		uint64 second = 0;
		std::memcpy(&first, &output(0, 0), sizeof(first));
		std::memcpy(&second, &output(1, 0), sizeof(second));
		checksum += first + second;
	}

	return checksum;
}
