#pragma once
// Host stand-in for the umbrella header VHAL.h, for the SWD host tests. The simulated System functions come from VhalSystem.h.
// AGPIO is the pin that the bit-banged driver takes by reference: a test subclass records the levels the driver drives.
#include <VhalSystem.h>
#include <Utilities/DataTypes.h>


class AGpio {
public:
	enum class Mode : uint8 {
		Input,
		Output
	};

	struct Parameters {
		Mode mode;
	};

	virtual ~AGpio() = default;

	virtual AGpio& SetParameters(Parameters parameters) = 0;
	virtual AGpio& SetState(bool state) = 0;
	virtual bool GetState() = 0;

	AGpio& Set() {
		return SetState(true);
	}

	AGpio& Reset() {
		return SetState(false);
	}
};
