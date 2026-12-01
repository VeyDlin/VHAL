# Repetitive

`Compensation::Repetitive`: a plug-in repetitive correction for an error that repeats with a known period, such as a load torque that turns with the shaft. The controller adds the correction to its PID output, and each period the correction learns from the error of the same phase in the period before.

```cpp
#include <Utilities/Math/Compensation/Repetitive/Repetitive.h>


using Repetitive = Compensation::Repetitive<+[] {
	return Compensation::RepetitiveBuilder<float>()
		.Period(200)
		.QFilter(1)
		.Learning(0.5f);
}>;


float Correction(Repetitive& repetitive, float referenceMinusFeedback) {
	return repetitive.Process(referenceMinusFeedback);
}
```

## The equation

The structure is the plug-in repetitive control of Wang, Wang and Wang (ACC 2005, WeC02.7, Fig. 1), with the compensator `Phi = 1` and the learning gain `K_g = L`, which is the simplified case the paper uses. The paper's Fig. 1 has a periodic signal generator made of the filter `Q`, a delay and a learning gain. The paper cites the stability theorem of Hara, Yamamoto, Omata and Nakano (IEEE TAC 33(7), 1988), restated in its Eq. (1). With `N` the period in samples, `M` the taps of the moving average `Q`, and `L` the learning gain, the correction at tick `k` is

    u(k) = (1 / M) sum_{i = 0..M-1} v(k - N - i),        v(k) = u(k) + L e(k)

which is `u(k) = Q [u(k - N) + L e(k - N)]` with `Q` the causal moving average. The block stores `v` in a `Signal::DelayLine` of `N + M - 1` values, and the average is the sum of the `M` taps read from it, divided by `M`. The shared `Filter/MovingAverage.h` is not used: it averages the samples it is given, so on the delayed stream it would need a second window of `M` values. With one tap, the correction is the learned value one period earlier.

The paper's own `Q` in its Eq. (2), `(z + 2 + z^-1) / 4`, is zero-phase and has no lag. The block's `Q` is a causal moving average: its `|Q| <= 1` holds at every frequency, but its lag is `(M - 1) / 2` samples, and the block has no phase lead to remove it.

## Learning gain and stability

The builder requires `0 < L <= 1`. Each stored value is an average of earlier stored values, with weights that sum to one, plus `L` times the error of its tick. Without an error the memory's largest value therefore does not grow. A gain above one overshoots the error it corrects, and the sign of the correction flips each period for an ideal memoryless plant; the range keeps the correction from overshooting, and it is refused above one.

The stability of a loop with the controller depends on the plant. The condition of Hara et al. (Eq. (1) in the paper) is that the roots of `1 + K P` lie inside the unit circle and that `|| Q (1 + K P)^-1 ||_inf < 1`, for the feedback controller `K` and the plant `P`. The block does not check that condition: the caller designs `K` and checks the plant.

## Builder rules

Each rule is checked on the finished builder, and a refusal names this class:

- `Repetitive: give Period`, `Repetitive: give QFilter`, `Repetitive: give Learning`: all three modules are required.
- `Repetitive: Period must be positive`: a period of zero samples has no memory.
- `Repetitive: QFilter taps must be positive`: a filter with no taps has no output.
- `Repetitive: Learning gain must be above zero and at most one`.

`Reset()` clears the memory, so the next period starts from zero, as a fresh object does.

## The phase lead

This block has no phase lead of `q` samples, which would shorten the memory to `N - q` and remove the lag of `Q`. The ACC paper's Fig. 1 splits its delay as `z^(-N+L)` and `z^(-L)`, with `L` the plant delay, so that split is a delay of the plant's own dynamics and does not give a lead of the memory. A lead needs its own source before it is offered.

## Size

The sizes are measured by `SizeProfiles.cmake`, with the object static in each probe so that its delay line is counted in RAM. The delay line holds `N + M - 1` floats.

| Configuration | Cortex-M4, hard float (text, bytes) | Cortex-M4, soft float (text) | Cortex-M0+ (text) | RAM |
|---|---|---|---|---|
| `Period(200).QFilter(1).Learning(0.5f)` | 72 | 440 | 1012 | 804 |
| `Period(200).QFilter(5).Learning(0.5f)` | 92 | 772 | 1728 | 820 |

The RAM is the delay line of `N + M - 1` floats, 800 bytes for a period of 200 and one tap, plus the four-byte write index. The five-tap filter adds 4 bytes per extra tap in RAM and about 20 bytes of hard-float text over the one-tap form. The block has no IQ form. Its memory accumulates the learning term of every period, and the configuration does not bound the error, so a stored value can leave the IQ range at run time, where a saturating product gives no refusal. It stays `float` or `double`.

The table is the image of the probe minus the image of the entry with no block, as for the other blocks.
