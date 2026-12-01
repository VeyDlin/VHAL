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

The structure is the plug-in repetitive control of Wang, Wang and Wang (ACC 2005, WeC02.7, Fig. 1), with the compensator `Phi = 1` and the learning gain `K_g = L`, which is the simplified case the paper uses. The paper's Fig. 1 has a periodic signal generator made of the filter `Q`, a delay and a learning gain. The paper cites the stability theorem of Hara, Yamamoto, Omata and Nakano (IEEE TAC 33(7), 1988), restated in its Eq. (1). With `N` the period in samples, `M` the taps of `Q`, `h = (M - 1) / 2`, and `L` the learning gain, the correction at tick `k` is

    u(k) = (1 / M) sum_{j = -h..h} v(k - N + j),        v(k) = u(k) + L e(k)

which is `u(k) = Q [u(k - N) + L e(k - N)]` with `Q` the centred box of `M` taps. The paper's own `Q` in its Eq. (2), `(z + 2 + z^-1) / 4`, is the triangular case of the zero-phase form with `M = 3`; the block chooses the box weights `1 / M` for every odd `M`. The block stores `v` in a `Signal::DelayLine` of `N - h` values, reads it at the depth `N - h` once per tick, and the box average (`Filter::MovingAverage`) of those reads is the mean of the taps at the delays `N - h` to `N + h`.

## Zero phase

The window is centred on the delayed sample, so `Q` has a real transfer function:

    Q(w) = (1 / M) sum_{j = -h..h} cos(j w) = sin(M w / 2) / (M sin(w / 2)),        w in (0, 2 pi)

The sum of `M` unit phasors has a modulus of at most `M`, so `|Q(w)| <= 1` at every frequency, with `Q = 1` at `w = 0`. The filter adds no phase, so the learned signal is not lagged. The window reads the stored sample `h` ticks before the delayed one at its latest, which is already stored in the loop because the period is longer than the window (`M < N`).

A causal window of `M` taps that reads `v(k - N - i)` for `i = 0..M-1` has the same magnitude at each frequency but a phase of `-(M - 1) w / 2`. The test of the block checks the centred form against a causal reference, and the causal form fails the check.

## Residual at a harmonic

The test plant is a unit delay, `y(k) = c(k - 1) + d(k)`, with the correction `c`, the disturbance `d` and the error `e = -y`. For a disturbance of harmonic `m` of the period, `d(k) = sin(w k)` with `w = 2 pi m / N`, the steady residual is `Y = H D` with

    H(w) = (1 - Q(w)) / (1 - Q(w) + Q(w) L e^(-jw))

so the residual has the amplitude `|H|`. With `M = 1`, `Q = 1` and `H = 0`: a one-tap memory cancels a periodic disturbance in the steady state. The test checks the last period of 40 periods against `Im(H e^(jwk))` at the tolerance of its bound.

## Norm condition

The stability of a loop with the controller depends on the plant. The condition of Hara et al. (Eq. (1) in the paper) is that the roots of `1 + K P` lie inside the unit circle and that `|| Q (1 + K P)^-1 ||_inf < 1`, for the feedback controller `K` and the plant `P`. With `Phi = 1`, `K = L` and the plant of a unit delay, `P = z^-1`, the roots of `1 + L z^-1` lie at `-L`, inside the circle for `L < 1`, and the supremum of `|Q| / |1 + L e^(-jw)|` is below one for `L < 2/3` at `M = 3`, since `|Q(pi)| = 1 / 3` and `|1 + L e^(-jw)| >= 1 - L`. The block does not check that condition: the caller designs `K` and checks the plant.

## Learning gain

The builder requires `0 < L <= 1`. Each stored value is an average of earlier stored values, with weights that sum to one, plus `L` times the error of its tick. Without an error the memory's largest value therefore does not grow. A gain above one overshoots the error it corrects, and the sign of the correction flips each period for an ideal memoryless plant; the range keeps the correction from overshooting, and it is refused above one.

## Builder rules

Each rule is checked on the finished builder, and a refusal names this class:

- `Repetitive: give Period`, `Repetitive: give QFilter`, `Repetitive: give Learning`: all three modules are required.
- `Repetitive: Period must be positive`: a period of zero samples has no memory.
- `Repetitive: QFilter taps must be positive`: a filter with no taps has no output.
- `Repetitive: QFilter taps must be odd`: a window with no centre sample has no zero-phase form.
- `Repetitive: QFilter taps must be below the period`: the window reads only samples of the last period.
- `Repetitive: Learning gain must be above zero and at most one`.

`Reset()` clears the memory, so the next period starts from zero, as a fresh object does.

## Phase lead

The block has no phase lead. A lead of `q` samples (`.Lead(samples)`) is deferred to issue #98: the source read for the block, Fig. 1 of Wang, Wang and Wang (2005) with the restatement of Hara et al. (1988), does not give a lead term that maps plainly to the memory's delay, and the block waits for one.

## Numeric type

The block is `float` and `double`; it has no IQ form. Its memory accumulates the learning term of every period, and the configuration does not bound the error, so a stored value can leave the IQ range at run time, where a saturating product gives no refusal.

## Context

`Process` changes the delay line and the window in one call, and `Reset` clears both. The block does not lock, so `Reset` is called from the tick's context, or the tick is held while it runs.

## Size

The sizes are measured by `SizeProfiles.cmake`, with the object static in each probe so that its delay line is counted in RAM. The delay line holds `N - h` floats, the depth of its one read per tick, and the box average (`Filter::MovingAverage`) holds the `M` taps, its sum and its index.

| Configuration | Cortex-M4, hard float (text, bytes) | Cortex-M4, soft float (text) | Cortex-M0+ (text) | RAM |
|---|---|---|---|---|
| `Period(200).QFilter(1).Learning(0.5f)` | 100 | 464 | 1040 | 816 |
| `Period(200).QFilter(5).Learning(0.5f)` | 156 | 840 | 2964 | 824 |

The RAM is the delay line of `N - h` floats, 800 bytes for a period of 200 and one tap, plus the average's window, sum and index. Against the direct sum of the taps that the block had before the box average (the five-tap row then: 92, 776, 1728 and 812), the average adds 64 bytes of hard-float text, 1236 bytes of Cortex-M0+ text and 12 bytes of RAM in the five-tap row. The Cortex-M0+ growth is larger than the design's estimate, and its cause is not yet attributed.

The table is the image of the probe minus the image of the entry with no block, as for the other blocks.
