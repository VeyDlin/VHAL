# PID::Table

```cpp
template<typename Type, std::size_t Rows>
struct PID::Table {
	struct Row {
		Type x;
		Type proportional;
		Type integral;
		Type derivative;
	};

	Row rows[Rows];
};
```

A gain schedule: each row gives the three gains at a schedule value `x`. The rows rise in `x`; the builder refuses a table whose first
column does not rise, with the message `PID: GainSchedule rows must rise in their first column`.

Between two rows the gains are interpolated linearly with `MathUtilities::Interpolation`. Outside the table each gain is the gain of the
nearest row. The schedule value is set with `SetScheduleValue` (see [Controller](Controller.md)).

```cpp
using TableGains = PID::Table<float, 3>;

constexpr TableGains gainRows = {{
	{0.0f, 1.0f, 0.1f, 0.0f},
	{50.0f, 2.0f, 0.2f, 0.0f},
	{100.0f, 3.0f, 0.3f, 0.0f}
}};

void ExampleGainTable() {
	VHAL_CHECK_NEAR(gainRows.rows[1].proportional, 2.0, 1e-6);
}
```

The gains in the table replace the constant gains of the same modules: `Proportional`, `Integral` and `Derivative` give the terms, and the
table gives their values while the controller has a schedule. The schedule of a `Table` is a value of the builder, so the table is
constant; a different schedule is a different controller type.

The schedule test of the builder interpolates at the rows, midway between two rows, and outside the table (see the wiki example
`ExampleScheduleAndRate` and the module test `CheckScheduleInterpolation`).
