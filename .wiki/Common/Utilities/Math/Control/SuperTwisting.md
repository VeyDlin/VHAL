# SuperTwisting

A discrete super-twisting sliding-mode controller. It acts on a sliding variable `s` (the error, or a sliding surface of the plant) and
forms a command with a square-root term and an integrator, so the command converges in finite time under a bounded perturbation. The
block is `SuperTwisting<make>`, and the configuration is built with `SuperTwistingBuilder<T>`, for `T` float or double.

```cpp
#include <Utilities/Math/Control/SlidingMode/SuperTwisting.h>
```

## Equations

The continuous system is the one of Moreno and Osorio, CDC 2008 (*A Lyapunov approach to second-order sliding mode controllers and
observers*), eq. (1), with the sign gain `k3` of that source called `k2` in this API:

```
x1' = -k1 |x1|^(1/2) sign(x1) + x2 + rho1(x, t)
x2' = -k2 sign(x1) + rho2(x, t)
```

The controller is the same system with `x1 = s` and `x2 = z + d`, where `z` is the integrator and `d` the perturbation. The discrete law,
with the period `h`, is one tick of `Resolve`:

```
u[k]   = -k1 sqrt(|s[k]|) sign(s[k]) + z[k]      (then the output limits and the rate limit)
z[k+1] = z[k] - k2 sign(s[k]) h
```

The integrator is not moved by the output limits, so a clamped command still integrates the switching term.

The gain condition is Theorem 3, eq. (7), of the same paper, for `|rho1| <= delta1 |x1|^(1/2)` and `|rho2| <= delta2` (eq. (6)): the
gains satisfy `k1 > 2 delta1` and `k2 > k1 (5 delta1 k1 + 6 delta2 + 4 (delta1 + delta2 / k1)^2) / (2 (k1 - 2 delta1))`. The block uses
the case of a perturbation bound `L` on the second channel only, `delta1 = 0` and `delta2 = L`, which is the case of a sliding variable
whose derivative is disturbed by a bounded-derivative term:

```
k1 > 0,    k2 > 3 L + 2 L^2 / k1^2
```

The paper's Theorem 3 gives finite-time convergence under these gains, with the time bound `T = 2 V(x0)^(1/2) / gamma` of its eqs. (2)
to (5). The TAC 2012 paper of the same authors, with a strict Lyapunov function, was not read: the constants here are those of the CDC
paper.

The builder's boundary is the sufficient condition of Theorem 3, not a necessary one. Theorem 3 needs the matrix Q of eq. (7) to be
positive definite; its determinant is `(k1^2 / 2) (k2 - 3 L - 2 L^2 / k1^2)`, so Q is positive definite exactly above the boundary. The
builder refuses a sign gain at or below the boundary, so it refuses some gains that would still converge, because the theorem does not
say that they fail. At `k1 = 4` and `L = 4` the boundary is 14: `Gains(4, 13.86)` is refused, and `Gains(4, 14.14)` is accepted.

The block also decreases the Lyapunov function V of eq. (2) without a margin gamma on the continuous model, on a state grid: the worst
case over the perturbation `|rho2| <= L` of Vdot is at most zero. At `k1 = 4` and `L = 4` that holds for every sign gain `k2 >= 6`, so it
holds at `14.14` and fails below 6 (at `k2 = 5.5` the state `x1 = 1`, `x2 = 6` gives Vdot up to 2). Between 6 and the boundary the decrease
holds but Theorem 3 does not assert convergence, which is the gap the builder keeps. At `x1 = 0` with `x2 != 0` the decrease holds in the
limit, since Vdot goes to minus infinity as `|x1|` goes to zero.

## Configurations

Smallest, the two gains as given:

```cpp
#include <Utilities/Math/Control/SlidingMode/SuperTwisting.h>

using Smallest = Control::SuperTwisting<+[] {
	return Control::SuperTwistingBuilder<float>()
		.Gains(1.0f, 0.5f)
		.FixedRate(1000);
}>;
```

Turns on: the two gains and the fixed rate; no limits, no perturbation bound.

Largest, the gains computed from the perturbation bound:

```cpp
#include <Utilities/Math/Control/SlidingMode/SuperTwisting.h>

using Largest = Control::SuperTwisting<+[] {
	return Control::SuperTwistingBuilder<float>()
		.Perturbation(4.0f)
		.OutputLimits(-10.0f, 10.0f)
		.OutputRateLimit(100.0f)
		.FixedRate(1000);
}>;
```

Turns on: the gains from `L = 4` at compile time, output limits and a rate limit.

With `Perturbation(L)` alone, the gains are `k1 = 2 sqrt(L)` and `k2 = 7 L`, which is twice the boundary `3 L + 2 L^2 / k1^2 = 3.5 L`, so the
condition holds with a margin. A configuration may give both `Gains(k1, k2)` and `Perturbation(L)`: then the gains are checked at compile
time, and a sign gain at or below the boundary is a compile error.

## Modules

| Module | Meaning | Rule |
|---|---|---|
| `Gains(k1, k2)` | the two gains as given | both positive; given once |
| `Perturbation(L)` | the bound on the perturbation's derivative; with no `Gains`, the gains are computed from it | `L > 0`; given once |
| `OutputLimits(min, max)` | the command is held in the range | `min <= max`; given once |
| `OutputRateLimit(rate)` | the output moves at most `rate` per second, in both directions | `rate > 0`; given once |
| `FixedRate(hz)` | the tick rate; the period is its inverse | required; `hz > 0` |

The builder accepts its modules in any order. A block with neither `Gains` nor `Perturbation` is refused with the message
`SuperTwisting: choose the gains with Gains(k1, k2) or the bound with Perturbation(L)`.

## Use

Once per tick, the sliding variable is set and `Resolve` returns the command:

```cpp
#include <Utilities/Math/Control/SlidingMode/SuperTwisting.h>

using Loop = Control::SuperTwisting<+[] {
	return Control::SuperTwistingBuilder<float>()
		.Perturbation(4.0f)
		.OutputLimits(-10.0f, 10.0f)
		.OutputRateLimit(100.0f)
		.FixedRate(1000);
}>;

float Tick(Loop& loop, float error) {
	loop.SetSliding(error);
	return loop.Resolve();
}
```

`SetGains(k1, k2)` replaces the gains at run time and returns a `ResultStatus`. A NaN, an infinity or a value that is not positive is
refused with `invalidParameter`; so is a sign gain that fails the condition for the block's `Perturbation(L)`. A value that does not fit
the number type is `outOfRange`. A refused value leaves the gains as they were. `SetOutputLimits` and `SetRateLimit` are declared only
with their modules and refuse the same way as the ADRC's setters.

```cpp
#include <Utilities/Math/Control/SlidingMode/SuperTwisting.h>
#include <Utilities/Result/ResultStatus.h>

using Loop = Control::SuperTwisting<+[] {
	return Control::SuperTwistingBuilder<float>()
		.Perturbation(4.0f)
		.FixedRate(1000);
}>;

ResultStatus Retune(Loop& loop) {
	return loop.SetGains(4.0f, 14.14f);
}
```

`Reset()` clears the integrator and the previous output. A NaN in the sliding variable makes the command a NaN, and the rate limit keeps
it, so the caller calls `Reset()` after such a tick.

## Accuracy

The tests (`Control/SlidingMode/.test/TestSuperTwisting.cpp`) check:

- the first ticks against their exact values: `u = -2` for `s = 4` with `k1 = 1`, the integrator `-0.0005` after one tick of `k2 = 0.5`
  at 1 kHz, and the sign of `s` taken as zero for `s = 0`;
- the output limits and the rate limit on a step of `-100`: `0.1` and `0.2` on the first two ticks, from `k1 = 4`, the clamp at 10 and
  the rate of 100 per second;
- the setters' refusals on both sides of the boundary (`k2 = 13.86` refused, `14.14` accepted for `L = 4`, `k1 = 4`) and the old gains
  kept after a refusal;
- the perturbed run below, for the gains on the condition (`k2 = 14.14`) and for the computed gains (`k1 = 4`, `k2 = 28`).

The perturbed run is a double integrator `x' = v`, `v' = U + d(t)` with `d(t) = sin(4 t)`, so `|d'| <= 4 = L`. The sliding variable is
`s = v + x` and `U = w - v`, so `s' = w + d`, which is eq. (1) with `rho2 = d'`. The controller ticks at 1 kHz and the plant is stepped
by Euler in 100 substeps. Two checks are made on the run:

- a stated envelope, `|s| <= 4 L h = 0.016` with `h = 1 ms`. It is stated before the run from the one-tick overshoot of the switching
  term and is not a derived bound. The run must enter it and stay in it to the end, and the entry must fall in the first 9 seconds.
- the bound of eq. (5) with `delta1 = 0` and `delta2 = L`: `T = 2 V(x0)^(1/2) / gamma`, with `P` from eq. (2) and the perturbed `Q` of
  the proof of Theorem 3. The derivation is in the test comment, and the entry tick must come before `T`. For the computed gains the bound is about 1200 seconds,
  which is much longer than the run; the check is loose, and the run's last second is the real test.

The teeth: the integrator step removed fails the sign test and the convergence run; the boundary without its `2 L^2 / k1^2` term fails the
setter refusal, the constant check and the compile-fail snippet `gains_outside_bound`.

## Number types

`float` and `double`. The block has no IQ form: the square root of the sliding variable and the sign gain's product with the period `k2 h`
are the products a fixed-point form would need range checks for, and the block carries none. The README gives the reason with the other
blocks.

## Size

Measured with the frame's size probes (`Control/SlidingMode/.test/size/`) against the same loop with the block replaced by the identity,
at `-Os`, in bytes (text and RAM):

| Case | M4 text | M4 RAM | M0+ text | M0+ RAM |
|---|---:|---:|---:|---:|
| Smallest: the two gains as given, fixed rate (float) | 112 | 16 | 3824 | 16 |
| Typical: perturbation bound and output limits, no rate limit (float) | 144 | 24 | 3868 | 24 |
| Largest: perturbation bound, output limits, output rate limit (float) | 196 | 32 | 3952 | 32 |

The Cortex-M4 rows are hard float (FPv4-SP, the hard ABI) and take the hardware square root; the Cortex-M0+ rows have no FPU, so the
arithmetic and the square root are software.

## Sources

- Moreno and Osorio, CDC 2008, eqs. (1) to (7) and Theorem 3: read from the page image.
- Moreno and Osorio, TAC 2012: not read.
- The Levant 1993 form of the continuous algorithm is not cited: it was not read for this block.
