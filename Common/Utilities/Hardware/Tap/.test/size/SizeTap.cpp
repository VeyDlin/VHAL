#include <Utilities/DataTypes.h>
#include <Utilities/Hardware/Tap/TapDetector.h>
#include <cstddef>

// One size program of the tap detector. Each input byte is one sample: the accelerometer reads the byte as a jerk on the Z axis, so the
// program reaches the tap and rejection queues. The program feeds the detector, then pops every tap and rejection, so the image holds
// the code of Update, PushTap, PopTap, PushRejection and PopRejection, and the queues' storage.


static TapDetector detector;


uint64 SizeRun(const uint8* data, std::size_t length) {
	uint64 sum = 0;
	for (std::size_t index = 0; index < length; index++) {
		TapDetector::Sample sample;
		sample.timestampUs = static_cast<uint64>(index) * 1000;
		sample.accelZ = static_cast<float>(data[index]) * 0.5f;
		detector.Update(sample);

		TapDetector::Tap tap;
		while (detector.PopTap(tap)) {
			sum += tap.timeUs + static_cast<uint64>(tap.face);
		}

		TapDetector::Rejection rejection;
		while (detector.PopRejection(rejection)) {
			sum += rejection.timeUs + static_cast<uint64>(rejection.reason);
		}
	}

	return sum;
}
