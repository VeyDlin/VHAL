#pragma once
// Host stand-in for the umbrella header VHAL.h, for the SWD host tests. The simulated System functions come from VhalSystem.h.
// AGPIO is the pin that the bit-banged driver takes by reference: a test subclass records the levels the driver drives.
#include <VhalSystem.h>
#include <Utilities/DataTypes.h>


class AGPIO {
public:
	enum class Mode : uint8 {
		Input,
		Output
	};

	struct Parameters {
		Mode mode;
	};

	virtual ~AGPIO() = default;

	virtual AGPIO& SetParameters(Parameters parameters) = 0;
	virtual AGPIO& SetState(bool state) = 0;
	virtual bool GetState() = 0;

	AGPIO& Set() {
		return SetState(true);
	}

	AGPIO& Reset() {
		return SetState(false);
	}
};
