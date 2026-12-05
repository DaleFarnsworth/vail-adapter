#ifndef SETTINGS_EEPROM_H
#define SETTINGS_EEPROM_H

#include <Arduino.h>
#include "adapter.h"
#include "memory.h"

// Prepares EEPROM emulation where the platform needs it (RP2040/RP2350).
// Call once in setup() before any other EEPROM function.
void initEEPROM();

// EEPROM operations for adapter settings
void saveSettingsToEEPROM(uint8_t keyerType, uint16_t ditDuration, uint8_t txNote);
void saveRadioKeyerModeToEEPROM(bool radioKeyerMode);
void savePaddleSwapModeToEEPROM(uint8_t paddleSwapMode);
void loadSettingsFromEEPROM(VailAdapter& adapter);
void loadRadioKeyerModeFromEEPROM(VailAdapter& adapter);
void loadPaddleSwapModeFromEEPROM(VailAdapter& adapter);
uint8_t loadToneFromEEPROM();
#ifdef HAS_DAC_SIDETONE
// Sidetone volume (CC64) and pitch (CC65), on DAC builds
void saveDacSettingsToEEPROM(uint8_t sidetoneVolume, uint16_t txFreqHz);
void loadDacSettingsFromEEPROM(VailAdapter& adapter);
#endif

// EEPROM operations for CW memory slots
uint16_t getEEPROMAddressForSlot(uint8_t slotNumber);
void saveMemoryToEEPROM(uint8_t slotNumber, const CWMemory& memory);
void loadMemoryFromEEPROM(uint8_t slotNumber, CWMemory& memory);
void clearMemoryInEEPROM(uint8_t slotNumber);
void loadMemoriesFromEEPROM(CWMemory memorySlots[]);

#endif // SETTINGS_EEPROM_H
