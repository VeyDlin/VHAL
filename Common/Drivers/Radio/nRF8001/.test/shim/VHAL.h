#pragma once
// Host stand-in for the VHAL umbrella header, for the nRF8001 host tests. The shared shim supplies the System functions; this file
// declares the SPI bus and the pins the transport takes by reference, with the members the transport and the adapter use. The
// tests subclass them to model the chip.
#include "../../../../../../.test/shim/VHAL.h"
#include <Utilities/Callback/Function.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstring>


class AGPIO {
public:
	enum class Mode : uint8 {
		Input,
		Output,
		InterruptFalling
	};

	enum class Pull : uint8 {
		Up,
		Down,
		None
	};

	struct Parameters {
		Mode mode = Mode::Input;
		Pull pull = Pull::None;
	};

	// The same member and setter as GPIOAdapter's, so the transport sets the callback as on the target.
	Callback::Function<void(bool state)> onInterrupt;


	virtual ~AGPIO() = default;

	void SetOnInterrupt(Callback::Function<void(bool state)> handler) {
		onInterrupt = handler;
	}

	virtual ResultStatus SetParameters(Parameters parameters) = 0;
	virtual void Set() = 0;
	virtual void Reset() = 0;
	virtual bool GetState() = 0;
};


class ASPI {
public:
	virtual ~ASPI() = default;

	template <typename DataType>
	ResultStatus WriteReadArray(DataType *txBuffer, DataType *rxBuffer, uint32 size) {
		return WriteReadBytes(reinterpret_cast<uint8 *>(txBuffer), reinterpret_cast<uint8 *>(rxBuffer), static_cast<uint32>(size * sizeof(DataType)));
	}

	virtual ResultStatus WriteReadBytes(uint8 *tx, uint8 *rx, uint32 size) = 0;

	virtual void Continuous(bool enable) {
		(void)enable;
	}
};
