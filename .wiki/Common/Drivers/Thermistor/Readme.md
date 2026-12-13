# Thermistor

NTC thermistor temperature measurement, split into the parts a program composes: a curve that converts between resistance and
temperature, an input model that converts between voltage or an ADC code and resistance, and one `Read` helper that joins them.

```cpp
#include <Drivers/Thermistor/Parts/B57861S0103.h>
```

---

## Four tasks

### Resistance to temperature

A curve has `Temperature(ohms)` and `Resistance(celsius)`. Each returns a `Result`; a value outside the curve's range is an
`outOfRange` error and is never extrapolated.

```cpp
#include <Drivers/Thermistor/Parts/B57861S0103.h>

float TemperatureFromResistance(float ohms) {
    return Thermistor::Parts::B57861S0103.Temperature(ohms).ValueOr(-273.0f);
}
```

### Voltage to temperature

A `Divider` states the pull-up resistor, the side the thermistor is on, an optional series resistor and the ADC bit count. The low
side is `supply --- pull-up --- node --- thermistor + series --- ground`; the high side is
`supply --- thermistor + series --- node --- pull-up --- ground`.

```cpp
#include <Drivers/Thermistor/Input/Divider.h>
#include <Drivers/Thermistor/Parts/B57861S0103.h>

constexpr Thermistor::Divider<float> divider{10000.0f, Thermistor::Side::low, 0.0f, 12};

float TemperatureFromVoltage(float volts) {
    return divider.FromVoltage(volts, 3.3f).ValueOr(-273.0f);
}
```

The voltage forms need the supply; the code forms are ratiometric and need no reference.

### ADC code to temperature

`Read` joins a divider and a curve. A divider fault (open, short, zero reference) is returned as it is.

```cpp
#include <Drivers/Thermistor/Input/Divider.h>
#include <Drivers/Thermistor/Parts/B57861S0103.h>
#include <Drivers/Thermistor/Read.h>
#include <Utilities/DataTypes.h>

constexpr Thermistor::Divider<float> divider{10000.0f, Thermistor::Side::low, 0.0f, 12};

float TemperatureFromCode(uint16 code) {
    return Thermistor::Read(Thermistor::Parts::B57861S0103, divider, code).ValueOr(-273.0f);
}
```

### Temperature to resistance or a code threshold

`Resistance` answers a temperature. `ToCode` answers the raw ADC code, and an interrupt can compare its raw reading with a
constant code: the curve and the division are both evaluated at build time, so no floating-point code runs at run time.

```cpp
#include <Drivers/Thermistor/Input/Divider.h>
#include <Drivers/Thermistor/Parts/B57861S0103.h>
#include <Utilities/DataTypes.h>

constexpr Thermistor::Divider<float> divider{10000.0f, Thermistor::Side::low, 0.0f, 12};
constexpr uint16 trip = divider.ToCode(Thermistor::Parts::B57861S0103.Resistance(75.0f), 12);

static_assert(trip > 0 && trip < 4095);
```

---

## Curves

| Curve | Definition |
|---|---|
| `Beta{r25, beta}` | R = R25 exp(B (1/T - 1/T25)); the reference temperature defaults to 25 degC |
| `SteinhartHart{a, b, c}` | 1/T = A + B ln R + C (ln R)^3; `FromPoints` computes the coefficients from three datasheet points |
| `Table<Type, Size>{...}` | Datasheet points, monotonic at compile time, binary search and interpolation in ln R |

A table is an `inline constexpr` object in flash. Its `consteval` constructor refuses a table that is not strictly increasing in
temperature or not strictly decreasing and positive in resistance.

---

## Parts

| Constant | Curve | Range |
|---|---|---|
| `Parts::B57541G1103F000` | table, datasheet curve 8307 | -55 to 250 degC |
| `Parts::B57861S0103` | table, datasheet curve 8016 | -55 to 155 degC |
| `Parts::GT103J1K` | Beta, B25/85 = 3977 K | -55 to 300 degC |
| `Parts::NTCSP163JF103FT1S` | table, 1 degC step data | -40 to 150 degC |

The `Fault` list is `outOfRange`, `open`, `shorted`, `zeroReference` and `invalidInput`. Each curve and each divider returns its
fault; `Read` passes it through.

A Callendar-Van Dusen curve for PT100 and PT1000 is the next curve family and is not part of this module yet.
