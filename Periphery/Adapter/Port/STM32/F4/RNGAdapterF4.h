#pragma once
#include <Adapter/RNGAdapter.h>
#include <Utilities/Time/Ticks.h>

#if defined(RNG)


using ARNG = class RNGAdapterF4;


// BSP: 48 MHz RNG kernel clock (PLL48CK) and the RNG bus clock enabled. The bus clock bit is RCC_AHB2ENR.RNGEN on
// F405, F407, F412 and the other F4 chips with RNG, and RCC_AHB1ENR.RNGEN on F410 (IsClockEnabled() selects it with
// the RCC_AHB1ENR_RNGEN define). RNG is present on STM32F405/F407/F410/F412/F413/F415/F417/F423/F427/F429/F437/F439/
// F469/F479; F411xE has no RNG and this header compiles empty there. RNG_IRQn is optional, see IrqHandler(). Clock tree
// and NVIC are not configured by this adapter. F4 RNG has no clock error detection (CED), so Initialization() skips
// that call on this family.
//
// What the BSP must do (the adapter never touches RCC or NVIC):
//   - Select the 48 MHz kernel clock for the RNG (PLL48CK). A wrong clock is reported as a clock error, never as a
//     weak value.
//   - Enable the RNG bus clock. Initialization() returns notReady while it is off.
//   - Leave the RNG interrupt unwired. The port never sets CR.IE, so the line does not fire. If the BSP wires it anyway
//     (RNG_IRQn), forward it to IrqHandler(); the handler only latches and clears the seed and clock error flags.
//
// Why polling: with CR.IE set the RNG asserts its interrupt on every DRDY and keeps the core in the ISR until someone
// reads DR. Read() therefore polls DRDY against System::GetMs() with Parameters::timeoutMs as the limit.
//
// Error recovery follows the reference manuals and ST's HAL. A seed or clock error stops the output, so the word in DR
// is never returned. Read() clears SEIS/CEIS, disables and enables the RNG (the restart ST's HAL recommends for a seed
// error) and returns invalidData. The next Read() succeeds once the hardware has reseeded. A clock error only clears
// once the clock is fixed; restarting while it persists is harmless.
class RNGAdapterF4: public RNGAdapter<RNG_TypeDef> {
private:
	bool initialized = false;
	volatile bool errorPending = false;


public:
	RNGAdapterF4() = default;


	RNGAdapterF4(RNG_TypeDef *rng):RNGAdapter(rng) {
	}


	~RNGAdapterF4() {
		if(peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}


	// Fallback for a wired RNG interrupt. Latches the seed or clock error so the next Read() reports it. The flags are
	// cleared here because the line stays asserted while they are set. Not declared in the RNGAdapter contract, so it
	// is not virtual and the BSP must call it on the concrete RNGAdapterF4 type.
	inline void IrqHandler() {
		if ((LL_RNG_IsActiveFlag_SEIS(rngHandle) != 0U) || (LL_RNG_IsActiveFlag_CEIS(rngHandle) != 0U)) {
			errorPending = true;
			LL_RNG_ClearFlag_SEIS(rngHandle);
			LL_RNG_ClearFlag_CEIS(rngHandle);
		}
	}


	virtual Result<uint32> Read() override {
		if(peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (!initialized) {
			return ResultStatus::noInit;
		}

		uint64 startMs = System::GetMs();

		while (true) {
			// Checked before DRDY: a word can be ready while a seed error is active, and that word has no entropy.
			if (errorPending || HasSourceError()) {
				RestartSource();
				return ResultStatus::invalidData;
			}

			if (LL_RNG_IsActiveFlag_DRDY(rngHandle) != 0U) {
				return LL_RNG_ReadRandData32(rngHandle);
			}

			if (Ticks::Elapsed(System::GetMs(), startMs, static_cast<uint64>(parameters.timeoutMs))) {
				return ResultStatus::timeout;
			}
		}
	}


	// Turns the RNG off with LL_RNG_DeInit, which pulses the RNG's own AHB2 reset bit. The RNG has no interrupt enabled by this
	// port and no transfer in flight, since Read() is blocking, so nothing else is ended. The clock and the kernel clock stay with
	// the BSP's afterPeripheryDeinitialization. A failed reset returns error and leaves the state and the after-hook alone.
	virtual ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if(status != ResultStatus::ok) {
			return status;
		}

		if(LL_RNG_DeInit(rngHandle) != ErrorStatus::SUCCESS) {
			return ResultStatus::error;
		}

		initialized = false;
		errorPending = false;
		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}


protected:
	virtual ResultStatus Initialization() override {
		initialized = false;

		if (rngHandle == nullptr) {
			return ResultStatus::invalidParameter;
		}

		ResultStatus status = BeforeInitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		if (!IsClockEnabled()) {
			return ResultStatus::notReady;
		}

		// Clock error detection is on whenever the peripheral has it. The hardware bit is CED = 0 for enabled, and the
		// LL call takes care of that inversion. The F4 RNG has no CED bit, so this call compiles out on this family.
		#if defined(RNG_CR_CED)
			LL_RNG_EnableClkErrorDetect(rngHandle);
		#endif

		// Start from clean error latches so a re-initialization does not report an error from before it.
		LL_RNG_ClearFlag_SEIS(rngHandle);
		LL_RNG_ClearFlag_CEIS(rngHandle);
		errorPending = false;
		LL_RNG_Enable(rngHandle);

		status = AfterInitialization();
		initialized = (status == ResultStatus::ok);
		return status;
	}


private:
	// The RNG enable bit sits on AHB1 on F410, and on AHB2 on the other F4 chips with an RNG.
	bool IsClockEnabled() const {
		#if defined(RCC_AHB1ENR_RNGEN)
			return LL_AHB1_GRP1_IsEnabledClock(LL_AHB1_GRP1_PERIPH_RNG) != 0U;
		#else
			return LL_AHB2_GRP1_IsEnabledClock(LL_AHB2_GRP1_PERIPH_RNG) != 0U;
		#endif
	}


	bool HasSourceError() const {
		if (LL_RNG_IsActiveFlag_SEIS(rngHandle) != 0U) {
			return true;
		}

		if (LL_RNG_IsActiveFlag_CEIS(rngHandle) != 0U) {
			return true;
		}

		if (LL_RNG_IsActiveFlag_SECS(rngHandle) != 0U) {
			return true;
		}

		return LL_RNG_IsActiveFlag_CECS(rngHandle) != 0U;
	}


	// Clears the error latches and restarts the source. Disabling RNGEN resets the RNG so it reseeds from the start;
	// clearing the latches first stops the interrupt line from staying asserted.
	void RestartSource() {
		LL_RNG_ClearFlag_SEIS(rngHandle);
		LL_RNG_ClearFlag_CEIS(rngHandle);
		LL_RNG_Disable(rngHandle);
		LL_RNG_Enable(rngHandle);
		errorPending = false;
	}
};

#endif
