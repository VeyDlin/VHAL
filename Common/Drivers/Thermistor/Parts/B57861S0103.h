#pragma once
#include <Drivers/Thermistor/Curve/Table.h>


namespace Thermistor::Parts {


// EPCOS B57861S0103, R25 = 10 kOhm, B25/100 = 3988 K. The points are the R/T curve 8016 of the datasheet, which gives the ratio
// to R25 every 5 degC from -55 to 155 degC; the resistances are that ratio times 10 kOhm.
inline constexpr Table<float, 43> B57861S0103({
	{-55.0f, 963000.0f},
	{-50.0f, 670100.0f},
	{-45.0f, 471700.0f},
	{-40.0f, 336500.0f},
	{-35.0f, 242600.0f},
	{-30.0f, 177000.0f},
	{-25.0f, 130400.0f},
	{-20.0f, 97070.0f},
	{-15.0f, 72930.0f},
	{-10.0f, 55330.0f},
	{-5.0f, 42320.0f},
	{0.0f, 32650.0f},
	{5.0f, 25390.0f},
	{10.0f, 19900.0f},
	{15.0f, 15710.0f},
	{20.0f, 12490.0f},
	{25.0f, 10000.0f},
	{30.0f, 8057.0f},
	{35.0f, 6531.0f},
	{40.0f, 5327.0f},
	{45.0f, 4369.0f},
	{50.0f, 3603.0f},
	{55.0f, 2986.0f},
	{60.0f, 2488.0f},
	{65.0f, 2083.0f},
	{70.0f, 1752.0f},
	{75.0f, 1481.0f},
	{80.0f, 1258.0f},
	{85.0f, 1072.0f},
	{90.0f, 917.7f},
	{95.0f, 788.5f},
	{100.0f, 680.0f},
	{105.0f, 588.6f},
	{110.0f, 511.2f},
	{115.0f, 445.4f},
	{120.0f, 389.3f},
	{125.0f, 341.7f},
	{130.0f, 300.9f},
	{135.0f, 265.4f},
	{140.0f, 234.8f},
	{145.0f, 208.3f},
	{150.0f, 185.3f},
	{155.0f, 165.3f}
});


}
