# Helper

Helper adapters that extend base peripherals with higher-level functionality.

## I2C

| Helper | Description |
|--------|-------------|
| [I2CMutexAdapter](/docs/Periphery/Adapter/Helper/I2c/I2cMutexAdapter.h) | Wraps I2C operations with a user-provided lock/unlock callback |

## TIM

| Helper | Description |
|--------|-------------|
| [ITIMHelper](/docs/Periphery/Adapter/Helper/Tim/ITimHelper.h) | Base helper for timer channel operations — frequency calculation, prescaler, compare |
| [TIMOutputCompareHelper](/docs/Periphery/Adapter/Helper/Tim/TimOutputCompareHelper.h) | Extends ITIMHelper with output compare features — frequency/duty control, PWM |
