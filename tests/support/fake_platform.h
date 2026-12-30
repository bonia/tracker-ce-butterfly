// Platform that has an SD card, a timer and nothing else. Include it in one file of a test.
#pragma once

#include "TrackerImpl.h"
#include "fake_fs.h"

inline FakeFs card;

class FakeTimer : public Timer
{
  public:
    uint32_t now = 0;
    uint32_t millis() override { return now; }
    uint32_t micros() override { return now * 1000; }
    void delay(int ms) override { now += ms; }
    uint32_t clockCycles() override { return 0; }
    uint32_t clockCyclesPerUs() override { return 180; }
};
inline FakeTimer fakeTimer;

class FakePlatform : public Platform
{
  public:
    void setPowerMode(bool) override {}
    void resetMCU() override {}
    void runBootloader(char*) override {}
    void setPowerButtonCallback(PowerButtonCallback) override {}
    bool getPowerButtonState() override { return false; }
    bool readForceStartUp() override { return false; }
    Sgtl5000* getCodecAudio() override { return nullptr; }
    Radio* getRadio() override { return nullptr; }
    SwitchGroup* getButtons() override { return nullptr; }
    SwitchGroup* getPads() override { return nullptr; }
    Leds* getLeds() override { return nullptr; }
    Battery* getBattery() override { return nullptr; }
    Timer* getTimer() override { return &fakeTimer; }
    Encoder* getEncoder() override { return nullptr; }
    DisplayDriver* getDisplayDriver() override { return nullptr; }
    UsbAudio* getUsbAudio() override { return nullptr; }
    UartMidi* getUartMidi() override { return nullptr; }
    UsbMidi* getUsbMidi() override { return nullptr; }
    ConfigManager* getConfigManager() override { return nullptr; }
    FileSystem* getFileSystem() override { return &card; }
    CrcCalculator* getCrcCalculator() override { return nullptr; }
    SystemInfo* getSystemInfo() override { return nullptr; }
    Usb* getUsb() override { return nullptr; }
};
inline FakePlatform fakePlatform;

void TrackerImpl::init(Platform*) {}
void TrackerImpl::update() {}
void TrackerImpl::updateAudioBuffers(void*, void*, int) {}
void TrackerImpl::updateInputAudioBuffers(void*, void*, int) {}
void (*TrackerImpl::getStartDisplayFunc())(Platform*) { return nullptr; }
Platform* TrackerImpl::getPlatform() { return &fakePlatform; }
TrackerImpl* TrackerImpl::getInstance()
{
    static TrackerImpl instance;
    return &instance;
}
