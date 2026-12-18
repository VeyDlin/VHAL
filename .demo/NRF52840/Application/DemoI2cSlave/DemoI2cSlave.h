#pragma once


// The I2C slave demo of the nRF52840: a small register map (I2cRegisterView) served over the TWIS1 slave of I2cSlaveAdapterNRF52. The
// slave is at address 0x50 on P0.17 (SCL) and P0.20 (SDA). Run configures the slave and serves the map in a thread loop until the board
// is reset. It is compiled only into the NRF52840I2cSlave image, which selects it with VHAL_I2C_SLAVE in Application.cpp.
namespace DemoI2cSlave {


void Run();


}
