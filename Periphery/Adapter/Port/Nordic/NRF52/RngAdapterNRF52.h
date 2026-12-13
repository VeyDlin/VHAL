#pragma once
#include <Adapter/RngAdapter.h>
#include <Utilities/Time/Ticks.h>


using ARng = class RngAdapterNRF52;


// The random number generator of the nRF52840 as RngAdapter. The RNG makes one byte at a time from its noise source. Each byte raises
// EVENTS_VALRDY and is read from VALUE (nrf52840.h, NRF_RNG_Type: EVENTS_VALRDY, VALUE, CONFIG and nothing else that carries data).
// One Read() returns a 32-bit word, which is four bytes, the first in the low byte. The adapter polls EVENTS_VALRDY, so it needs no interrupt.
//
// Bias correction. CONFIG.DERCEN (RNG_CONFIG_DERCEN) turns on the von Neumann corrector that removes the bias of the raw bits, at the cost of
// a lower rate. It is on by default, and nrfx turns it on by default too (nrfx_rng.h, the default configuration, error_correction = true, and
// nrfx_rng.c, nrfx_rng_init, which calls nrf_rng_error_correction_enable when the flag is set). SetErrorCorrection(false) turns it off, for a
// test of the raw source. The setting takes effect at SetParameters().
//
// The rate. The nRF52840 datasheet figure for the time of one byte is not in this repository, and the MDK gives none. The rate that the chip
// gives is the one the self-test measures on the board, and the self-test prints it in Mbit/s. This adapter makes no claim of its own.
//
// The source is never stopped: SetParameters() starts it, and it runs until Deinitialization(). The first byte is checked in SetParameters(),
// so a source that does not produce a byte in time is reported there. The RNG has no seed or clock error flag in the MDK, so invalidData
// is never returned: a source that stops producing gives timeout.
//
// The clock. The RNG needs no clock setting.
//
//   RngAdapterNRF52 rng(NRF_RNG);
class RngAdapterNRF52 : public RngAdapter<NRF_RNG_Type> {
private:
	bool errorCorrection = true;


public:
	RngAdapterNRF52() = default;

	RngAdapterNRF52(NRF_RNG_Type* rng) : RngAdapter(rng) {
	}


	// True (the default) turns on the bias correction, CONFIG.DERCEN. The setting takes effect at SetParameters().
	void SetErrorCorrection(bool value) {
		errorCorrection = value;
	}


	// One 32-bit word: four bytes, each a VALRDY event, all within Parameters::timeoutMs. timeout when a byte does not come in time, and
	// noInit before SetParameters() succeeds.
	virtual Result<uint32> Read() override {
		if (peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		uint32 startTick = System::GetTick32();
		uint32 word = 0U;
		for (uint8 byteIndex = 0; byteIndex < 4U; byteIndex++) {
			ResultStatus status = WaitForByte(startTick);
			if (status != ResultStatus::ok) {
				return status;
			}

			word |= (rngHandle->VALUE & 0xFFU) << (8U * byteIndex);
			rngHandle->EVENTS_VALRDY = 0U;
		}

		return word;
	}


	// Stops the generator. The next SetParameters() starts it again.
	virtual ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		rngHandle->TASKS_STOP = RNG_TASKS_STOP_TASKS_STOP_Trigger;
		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}


protected:
	// The bias correction is set while the generator is stopped, then the generator starts and one byte is checked, within the timeout.
	virtual ResultStatus Initialization() override {
		ResultStatus status = BeforeInitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		rngHandle->TASKS_STOP = RNG_TASKS_STOP_TASKS_STOP_Trigger;
		rngHandle->SHORTS = 0U;
		rngHandle->INTENCLR = RNG_INTENCLR_VALRDY_Msk;
		rngHandle->EVENTS_VALRDY = 0U;
		if (errorCorrection) {
			rngHandle->CONFIG = RNG_CONFIG_DERCEN_Enabled;
		} else {
			rngHandle->CONFIG = RNG_CONFIG_DERCEN_Disabled;
		}

		rngHandle->TASKS_START = RNG_TASKS_START_TASKS_START_Trigger;

		uint32 startTick = System::GetTick32();
		status = WaitForByte(startTick);
		if (status != ResultStatus::ok) {
			return status;
		}

		static_cast<void>(rngHandle->VALUE);
		rngHandle->EVENTS_VALRDY = 0U;

		return AfterInitialization();
	}


private:
	// Waits for EVENTS_VALRDY, up to the timeout counted from startTick. The timeout is the one of the parameters.
	ResultStatus WaitForByte(uint32 startTick) {
		while (rngHandle->EVENTS_VALRDY == 0U) {
			if (Ticks::Exceeded(System::GetTick32(), startTick, parameters.timeoutMs)) {
				return ResultStatus::timeout;
			}
		}

		return ResultStatus::ok;
	}
};
