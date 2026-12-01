#include <Utilities/DataTypes.h>
#include <Utilities/Math/Control/StateSpace/StateSpace.h>
#include <cstddef>
#include <cstring>


// The largest configuration in float: four states, two inputs and two outputs, with state feedback and a reference gain. The values
// are those of the wiki page.


namespace {


constexpr Matrix<4, 4, float> a4{{0.9f, 0.1f, 0.0f, 0.0f, 0.0f, 0.9f, 0.1f, 0.0f, 0.0f, 0.0f, 0.8f, 0.1f, 0.0f, 0.0f, 0.0f, 0.8f}};
constexpr Matrix<4, 2, float> b4{{0.1f, 0.0f, 0.0f, 0.1f, 0.0f, 0.1f, 0.1f, 0.0f}};
constexpr Matrix<2, 4, float> c4{{1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f}};
constexpr Matrix<2, 2, float> d4{{0.0f, 0.0f, 0.0f, 0.0f}};
constexpr Matrix<2, 4, float> k4{{0.2f, 0.1f, 0.0f, 0.0f, 0.0f, 0.0f, 0.2f, 0.1f}};
constexpr Matrix<2, 2, float> nbar4{{0.5f, 0.0f, 0.0f, 0.5f}};


using Block = Control::StateSpace<+[] {
	return Control::StateSpaceBuilder<float>()
		.System(a4, b4, c4, d4)
		.StateFeedback(k4)
		.Reference(nbar4)
		.FixedRate(1000);
}>;


static Block block;


}


uint64 SizeRun(const uint8* data, std::size_t length) {
	uint64 checksum = 0;
	ColumnVector<4, float> estimate{};
	ColumnVector<2, float> reference{};
	for (std::size_t index = 0; index < length; index++) {
		float sample = static_cast<float>(data[index]) * (1.0f / 255.0f);
		estimate(0, 0) = sample;
		reference(0, 0) = sample;
		reference(1, 0) = 1.0f - sample;
		ColumnVector<2, float> command = block.Control(reference, estimate);
		ColumnVector<2, float> output = block.Update(command);
		uint32 first = 0;
		uint32 second = 0;
		std::memcpy(&first, &output(0, 0), sizeof(first));
		std::memcpy(&second, &output(1, 0), sizeof(second));
		checksum += first + second;
	}

	return checksum;
}
