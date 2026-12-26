// RadioLib's LR-FHSS transmitter, left out of the STM32 images: about 2.4 KB that MeshCore never
// uses, on boards whose flash is full. RadioLib has no switch for it, and SX126x::stageMode refers
// to it whatever the modem is, so the linker keeps it. platformio.ini ([stm32_base], --wrap) leads
// the four calls into SX126x_LR_FHSS.cpp here instead, and the code behind them falls away. Only a send
// that reads the radio's mode wrong comes here. It fails before any of the packet is written to the radio, and MeshCore
// goes back to receiving. If RadioLib renames them, the image only grows; when RadioLib is updated, check that their arguments and return types are still these (7.8.1).
#include <RadioLib.h>

extern "C" {
int16_t __wrap__ZN6SX126x17buildLRFHSSPacketEPKhjPhPjS3_S3_(void*, const uint8_t*, size_t, uint8_t*, size_t*, size_t*, size_t*) {
  return RADIOLIB_ERR_UNSUPPORTED;
}
int16_t __wrap__ZN6SX126x11resetLRFHSSEv(void*) { return RADIOLIB_ERR_UNSUPPORTED; }
uint16_t __wrap__ZN6SX126x10stepLRFHSSEv(void*) { return 0; }
int16_t __wrap__ZN6SX126x12setLRFHSSHopEh(void*, uint8_t) { return RADIOLIB_ERR_UNSUPPORTED; }
}
