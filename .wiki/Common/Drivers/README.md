# Drivers

## The layout rule

- `Drivers` holds chips and buses, `Protocols` holds protocol stacks, `Utilities` holds the rest.
- A folder carries the vendor part name, the files carry C++ names, and no folder name holds `+`.

## Status

One section per category, one row per part. A row is `done` when the driver is in the repository, linked to its page where one
exists, and `planned` when it is not written yet.

- A family folder (`24xx`, `BQ2579x`) holds the shared driver, and a part folder sits on it where the part differs.
- Shared contracts stay at the category level: `IDisplay` in [Display](Display/README.md), and `IBlockDevice` with
  [Block Device](Memory/BlockDevice/README.md) in Memory.
- The buses that chip drivers talk through and the protocol stacks are not in this list; they are moved by a later part of #59.

---

## ADC

| Part | Status |
|---|---|
| AD7124-x | planned |
| AD7193 | planned |
| AD7606 | planned |
| ADS1118 | planned |
| ADS1220 | planned |
| ADS1256 | planned |
| ADS126x | planned |
| ADS131M0x | planned |
| ADS1x15 | planned |
| CS1237 | planned |
| HX711 | planned |
| MCP342x | planned |
| MCP3564 | planned |
| MCP3x08 | planned |
| NAU7802 | planned |

## Audio

| Part | Status |
|---|---|
| ES7210 | planned |
| ES8311 | planned |
| ES8388 | planned |
| ICS-43434 | planned |
| INMP441 | planned |
| MAX9814 | planned |
| MAX98357A | planned |
| MP34DT0x | planned |
| NS4168 | planned |
| PAM8403 | planned |
| PCM5102A | planned |
| SGTL5000 | planned |
| SPH0645LM4H | planned |
| TAS5805M | planned |
| TLV320AIC3204 | planned |
| VS1053B | planned |
| WM8960 | planned |
| YX5200 | planned |

## Battery

| Part | Status |
|---|---|
| ADBMS1818 | planned |
| AEM10941 | planned |
| BQ2407x | planned |
| BQ2419x | planned |
| BQ24295 | planned |
| BQ25120A | planned |
| BQ25180 | planned |
| BQ255xx | planned |
| BQ25601 | planned |
| BQ25606 | planned |
| BQ2579x | done |
| BQ2589x | planned |
| BQ27220 | planned |
| BQ2742x | planned |
| [BQ27441-G1](Battery/BQ27441-G1/README.md) | done |
| BQ27Z561 | planned |
| BQ28Z610 | planned |
| BQ2970x | planned |
| [BQ34Z100-G1](Battery/BQ34Z100-G1/README.md) | done |
| BQ40Z50 | planned |
| BQ40Z80 | planned |
| BQ76952 | planned |
| BQ769x0 | planned |
| CN3065 | planned |
| CN3791 | planned |
| CW2015 | planned |
| DS2438 | planned |
| DW01A_FS8205A | planned |
| INA22x | planned |
| IP5306 | planned |
| ISL94202 | planned |
| LC709203F | planned |
| LTC294x | planned |
| LTC4054 | planned |
| LTC4150 | planned |
| LTC4162 | planned |
| LTC681x | planned |
| MAX1704x | planned |
| MAX17055 | planned |
| MAX1726x | planned |
| MAX17320 | planned |
| MCP7383x | planned |
| MCP73871 | planned |
| S-8261 | planned |
| STC311x | planned |
| SY6970 | planned |
| TP4054 | planned |
| TP4056 | planned |
| [MP2664](Battery/MP2664/README.md) | done |
| RT9467 | done |

## Biomedical

| Part | Status |
|---|---|
| AD5933 | planned |
| AD594x | planned |
| AD8232 | planned |
| ADS1292R | planned |
| ADS1293 | planned |
| ADS1298 | planned |
| ADS1299 | planned |
| AFE4404 | planned |
| AFE4490 | planned |
| AFE4900 | planned |
| MAX30001 | planned |
| MAX30003 | planned |
| MAX30009 | planned |
| MAX30101 | planned |
| MAX30102 | planned |
| MAX32664 | planned |
| MAX86150 | planned |

## Camera

| Part | Status |
|---|---|
| GC0308 | planned |
| GC2145 | planned |
| HM01B0 | planned |
| HM0360 | planned |
| OV2640 | planned |
| OV3660 | planned |
| OV5640 | planned |
| OV7670 | planned |

## Cellular

| Part | Status |
|---|---|
| A7670E | planned |
| BG95 | planned |
| EC25 | planned |
| SIM7080G | planned |
| SIM7600 | planned |
| SIM800L | planned |

## Clock

| Part | Status |
|---|---|
| AD9833 | planned |
| AD9850 | planned |
| ADF4351 | planned |
| Si5351A | planned |

## Crypto

| Part | Status |
|---|---|
| ATECC608x | planned |
| ATSHA204A | planned |
| OPTIGATrustM | planned |
| SE050 | planned |
| STSAFE-A110 | planned |

## DAC

| Part | Status |
|---|---|
| AD5693R | planned |
| AD5791 | planned |
| DAC8563 | planned |
| MCP4725 | planned |
| MCP4728 | planned |
| MCP4x22 | planned |

## Display

Category page: [Display](Display/README.md).

| Part | Status |
|---|---|
| GC9A01 | planned |
| HD44780 | planned |
| HT1621 | planned |
| ILI9341 | planned |
| ILI948x | planned |
| LS013B7DH03 | planned |
| RA8875 | planned |
| RM67162 | planned |
| SH110x | planned |
| SH8601 | planned |
| SSD1306 | planned |
| SSD1309 | planned |
| SSD1327 | planned |
| SSD1351 | planned |
| SSD168x | planned |
| SSD1963 | planned |
| ST7565_UC1701 | planned |
| ST7701S | planned |
| ST7735 | planned |
| [ST7789](Display/ST7789/README.md) | done |
| ST7796S | planned |
| ST7920 | planned |
| UC81xx | planned |

## Encoder

| Part | Status |
|---|---|
| AMT10x | planned |
| AS5047P | planned |
| AS5048x | planned |
| AS5600 | planned |
| MA730 | planned |
| MT6701 | planned |
| MT6816 | planned |
| MT6835 | planned |
| TLE5012B | planned |

## EnergyMeter

| Part | Status |
|---|---|
| ADE7953 | planned |
| ADE9000 | planned |
| ATM90E26 | planned |
| ATM90E32 | planned |
| BL0937 | planned |
| BL0940 | planned |
| BL0942 | planned |
| CSE7766 | planned |
| HLW8012 | planned |

## Environment

| Part | Status |
|---|---|
| ADT74x0 | planned |
| AHTxx | planned |
| AM2320 | planned |
| BME280 | planned |
| BME68x | planned |
| BMP180 | planned |
| BMP280 | planned |
| BMP3xx | planned |
| BMP58x | planned |
| CCS811 | planned |
| DHTxx | planned |
| DPS3xx | planned |
| DS18B20 | planned |
| ENS160 | planned |
| HDC1080 | planned |
| HDC2080 | planned |
| HDC3022 | planned |
| HS3003 | planned |
| HTS221 | planned |
| HTU21D | planned |
| HTU31D | planned |
| ICP-10111 | planned |
| ICP-20100 | planned |
| LM75x | planned |
| LPS22DF | planned |
| LPS22Hx | planned |
| LPS33HW | planned |
| MAX30205 | planned |
| MCP9808 | planned |
| MH-Z19x | planned |
| MPRLS | planned |
| MPXV7002DP | planned |
| MQ-x | planned |
| MS4525DO | planned |
| MS5607 | planned |
| MS5611 | planned |
| MS5837 | planned |
| PMSx003 | planned |
| SCD30 | planned |
| SCD4x | planned |
| SDPxxx | planned |
| SEN5x | planned |
| SEN66 | planned |
| SGP30 | planned |
| SGP4x | planned |
| SHT3x | planned |
| SHT4x | planned |
| SHT85 | planned |
| SHTC3 | planned |
| SPL06-001 | planned |
| SPS30 | planned |
| STTS22H | planned |
| SenseairS8 | planned |
| Si7021 | planned |
| TMP117 | planned |
| TMP1x2 | planned |

## Ethernet

| Part | Status |
|---|---|
| CH390H | planned |
| DP83848 | planned |
| ENC28J60 | planned |
| IP101GR | planned |
| KSZ8081 | planned |
| LAN87xxA | planned |
| RTL8201F | planned |
| W5500 | planned |

## Fan

| Part | Status |
|---|---|
| EMC2101 | planned |
| EMC230x | planned |
| MAX31790 | planned |

## GNSS

| Part | Status |
|---|---|
| ATGM336H | planned |
| L76K | planned |
| LC29H | planned |
| MAX-M10S | planned |
| NEO-6M | planned |
| NEO-M8N | planned |
| PA1010D | planned |
| ZED-F9P | planned |

## Haptics

| Part | Status |
|---|---|
| DRV2605L | planned |

## IOExpander

| Part | Status |
|---|---|
| 74HC165 | planned |
| 74HC595 | planned |
| AW9523 | planned |
| CH422G | planned |
| MCP23008 | planned |
| MCP23x17 | planned |
| PCF857x | planned |
| SX1509 | planned |
| TCA64xx | planned |
| xCA9548A | planned |
| xCA9555 | planned |

## LED

| Part | Status |
|---|---|
| APA102_SK9822 | planned |
| HT16K33 | planned |
| IS31FL3731 | planned |
| IS31FL3741 | planned |
| LP50xx | planned |
| LP5562 | planned |
| MAX7219 | planned |
| PCA9685 | planned |
| TLC5940 | planned |
| TLC5947 | planned |
| TM1637 | planned |
| TM1638 | planned |
| WS2812B_SK6812 | planned |

## Memory

Shared contract: [Block Device](Memory/BlockDevice/README.md) (`IBlockDevice`, `RamBlockDevice`) stays at this level.

| Part | Status |
|---|---|
| [24AA02E48](Memory/24xx/README.md) | done |
| [24xx](Memory/24xx/README.md) | done |
| APS6404L | planned |
| GD25Qxx | planned |
| MB85RC256V_FM24CL64 | planned |
| MB85RS_FM25V | planned |
| MR25H40 | planned |
| W25N01GV | planned |
| W25Qxx | planned |

## Motion

| Part | Status |
|---|---|
| ADIS16470 | planned |
| ADXL335 | planned |
| ADXL343 | planned |
| ADXL345 | planned |
| ADXL35x | planned |
| ADXL362 | planned |
| ADXL372 | planned |
| AK099xx | planned |
| AK8963 | planned |
| BHIx60 | planned |
| BMA400 | planned |
| BMA456 | planned |
| BMI088 | planned |
| BMI160 | planned |
| BMI270 | planned |
| BMI323 | planned |
| BMM150 | planned |
| BMM350 | planned |
| BNO055 | planned |
| BNO08x | planned |
| H3LIS331DL | planned |
| HMC5883L | planned |
| ICM-206xx | planned |
| ICM-20948 | planned |
| ICM-42605 | planned |
| ICM-42670-P | planned |
| ICM-42688-P | planned |
| ICM-45686 | planned |
| IIS3DWB | planned |
| ISM330DHCX | planned |
| IST8310 | planned |
| KX134 | planned |
| LIS2DH12 | planned |
| LIS2DW12 | planned |
| LIS2MDL | planned |
| LIS3DH | planned |
| LIS3DSH | planned |
| LIS3MDL | planned |
| LSM303AGR | planned |
| LSM6DS3TR-C | planned |
| LSM6DSO32 | planned |
| LSM6DSOx | planned |
| LSM6DSV16X | planned |
| LSM6DSx | planned |
| LSM9DS1 | planned |
| MLX90393 | planned |
| MMA845x | planned |
| MMC5603 | planned |
| MMC5983MA | planned |
| MPU-6050 | planned |
| MPU-6500 | planned |
| MPU-9250 | planned |
| QMC5883L | planned |
| QMI8658 | planned |
| RM3100 | planned |
| SC7A20 | planned |
| TLV493D-A1B6 | planned |
| TMAG5273 | planned |
| [MPU-6886](Motion/MPU-6886/README.md) | done |

## Motor

| Part | Status |
|---|---|
| A4988 | planned |
| BTS7960 | planned |
| DRV8301 | planned |
| DRV8302 | planned |
| DRV8313 | planned |
| DRV8316 | planned |
| DRV8323 | planned |
| DRV8825 | planned |
| DRV8833 | planned |
| DRV8871 | planned |
| DynamixelXLx30 | planned |
| L298N | planned |
| L6470_powerSTEP01 | planned |
| L6474 | planned |
| SG90_MG996R | planned |
| STS3215 | planned |
| TB6612FNG | planned |
| TMC2130 | planned |
| TMC220x | planned |
| TMC4671 | planned |
| TMC5160 | planned |
| VNH5019 | planned |

## NFC

| Part | Status |
|---|---|
| CLRC663 | planned |
| MFRC522 | planned |
| PN532 | planned |
| PN71x0 | planned |
| RDM6300 | planned |
| ST25R3916 | planned |

## Optical

| Part | Status |
|---|---|
| A121 | planned |
| APDS-9960 | planned |
| AS726x | planned |
| AS7341 | planned |
| AS7343 | planned |
| BGT60TR13C | planned |
| BH1750 | planned |
| HC-SR04 | planned |
| LD2410 | planned |
| LTR-390UV | planned |
| LTR-3xx | planned |
| MAX44009 | planned |
| OPT3001 | planned |
| TCS34725 | planned |
| TF-Luna_TFmini-S | planned |
| TMF8801 | planned |
| TMF882x | planned |
| TSL2591 | planned |
| VCNL4040 | planned |
| VEML7700 | planned |
| VL53L0X | planned |
| VL53L1X | planned |
| VL53L4CD | planned |
| VL53L4CX | planned |
| VL53L5CX | planned |
| VL53LxCX | planned |
| VL6180X | planned |

## PMIC

| Part | Status |
|---|---|
| AXP192 | planned |
| AXP2101 | planned |
| MAX7765x | planned |
| nPM1100 | planned |
| nPM1300 | planned |

## Potentiometer

| Part | Status |
|---|---|
| MCP4018 | planned |
| MCP41010 | planned |
| MCP4131 | planned |
| MCP4551 | planned |
| X9C103 | planned |

## PowerMonitor

| Part | Status |
|---|---|
| ACS37800 | planned |
| ACS712 | planned |
| INA18x_INA240 | planned |
| INA219 | planned |
| INA226 | planned |
| INA238 | planned |
| INA260 | planned |
| INA3221 | planned |
| PAC1934 | planned |

## RTC

| Part | Status |
|---|---|
| AB1805 | planned |
| DS1302 | planned |
| DS1307 | planned |
| DS3231 | planned |
| MCP7940N | planned |
| PCF2129 | planned |
| PCF85063A | planned |
| PCF8563_BM8563 | planned |
| RV-3028-C7 | planned |
| RV-8803 | planned |

## Radio

| Part | Status |
|---|---|
| CC1101 | planned |
| CC2500 | planned |
| LLCC68 | planned |
| LR11xx | planned |
| RFM69HCW | planned |
| SX126x | planned |
| SX127x | planned |
| SX128x | planned |
| Si4463 | planned |
| nRF24L01 | planned |
| [nRF8001](Radio/nRF8001/README.md) | done |

## Thermocouple

| Part | Status |
|---|---|
| AMG8833 | planned |
| MAX31855 | planned |
| MAX31856 | planned |
| MAX31865 | planned |
| MAX6675 | planned |
| MCP960x | planned |
| MLX90614 | planned |
| MLX90640 | planned |
| MLX90641 | planned |
| [Thermistor](Thermocouple/Thermistor/README.md) | done |

## Touch

| Part | Status |
|---|---|
| AT42QT1070 | planned |
| CAP1188 | planned |
| CST816S | planned |
| FT5xxx | planned |
| FT6xxx | planned |
| GT911 | planned |
| MPR121 | planned |
| TSC2007 | planned |
| TTP223 | planned |
| XPT2046 | planned |

## Transceiver

| Part | Status |
|---|---|
| ISO1050 | planned |
| MAX13487 | planned |
| MAX3232 | planned |
| MAXx485 | planned |
| MCP2515 | planned |
| MCP251xFD | planned |
| SN65HVD230 | planned |
| TCAN1042 | planned |
| TJA105x | planned |

## USB

| Part | Status |
|---|---|
| AP33772 | planned |
| CH224K | planned |
| CH347 | planned |
| CH34x | planned |
| CP2102x | planned |
| CYPD3177 | planned |
| FT2232H | planned |
| FT232RL | planned |
| FUSB302B | planned |
| HUSB238 | planned |
| IP2721 | planned |
| STUSB4500 | planned |
| TPS25750 | planned |
| TPS6598x | planned |
| TUSB320 | planned |
