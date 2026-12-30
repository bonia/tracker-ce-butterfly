#include "check.h"
#include "fileManager.h"
#include "mtAudioEngine.h"
#include "mtConfig.h"

#include "performanceMode/performanceEngine.h"
#include "performanceMode/performanceFx.h"

strMtProject mtProject;
strMtConfig mtConfig;
void saveConfig() {}
void saveConfigAsap() {}

namespace
{
constexpr int kTracks = 16;
// The value every FX has on every track, 0 if it is off
int tuneOn[kTracks], volumeOn[kTracks], globalOn;

void none(uint8_t, int16_t) {}
void none(uint8_t) {}
const fxSetup plain = { -100, 100 };
const fxSetup global = { 0, 50, nullptr, 0, 0, 0, true };
} // namespace

extern strPerformDataSource performanceDataSource[];
cPerformEngine performance(4, performanceDataSource, 1);

namespace
{
cPerformFx fxNone(0, "None", none, none, &plain);
cPerformFx fxTune(
  1, "Tune", [](uint8_t t, int16_t v) { tuneOn[t] = v; }, [](uint8_t t) { tuneOn[t] = 0; }, &plain);
cPerformFx fxVolume(
  2, "Volume", [](uint8_t t, int16_t v) { volumeOn[t] = v; }, [](uint8_t t) { volumeOn[t] = 0; }, &plain);
cPerformFx fxGlobal(
  3, "Global", [](uint8_t, int16_t v) { globalOn = v; }, [](uint8_t) { globalOn = 0; }, &global);

auto& places = mtConfig.values.perfFxPlaces;
auto& values = mtConfig.values.perfFxValues;
auto& rows = mtConfig.values.perfSelectedValues;

// Slots 0, 1, 2 hold Tune, Volume, Global; tracks 0 and 1 are in use
void begin()
{
    performance.turnOff();
    for (int slot = 0; slot < 12; slot++)
    {
        places[slot] = slot < 3 ? slot + 1 : 0;
        rows[slot] = 0;
        for (int row = 0; row < 4; row++)
            values[slot][row] = row * 10 + slot;
        performance.clearCC(slot);
        performance.setSlotState(slot, 0);
    }
    performance.loadSelectedValuesToTempValues();
    performance.setTrackState(0, 1);
    performance.setTrackState(1, 1);
}
void press(int slot, int row)
{
    performance.setSelectedRow(slot, row);
    performance.setSlotState(slot, 1);
    performance.loadSlotFxValues(slot);
}
std::string shown(int slot, int row)
{
    char text[32] = "";
    performance.fillSlotFxValue(slot, row, text);
    return text;
}
} // namespace

TEST("a pad turns the FX on for the tracks in use, the first row turns it off")
{
    begin();
    press(0, 2);
    CHECK_EQ(tuneOn[0], 20);
    CHECK_EQ(tuneOn[1], 20);
    CHECK_EQ(tuneOn[2], 0);
    press(2, 1);
    CHECK_EQ(globalOn, 12);
    press(0, 0);
    CHECK_EQ(tuneOn[0], 0);
}

TEST("adding and removing a track")
{
    begin();
    press(0, 3);
    performance.toggleTrackState(5);
    CHECK_EQ(tuneOn[5], 30);
    performance.toggleTrackState(5);
    CHECK_EQ(tuneOn[5], 0);
}

TEST("choosing another FX ends the one that was on")
{
    begin();
    press(0, 2);
    performance.changeSlotFx(0, 1);
    CHECK_EQ(tuneOn[0], 0);
    CHECK_EQ(places[0], 2);
    CHECK_EQ(rows[0], 0);
    press(2, 1);
    performance.changeSlotFx(2, -1);
    CHECK_EQ(globalOn, 0);
}

TEST("pasting over an FX that is on ends it")
{
    begin();
    performance.copySlotFx(1);
    press(0, 2);
    performance.pasteSlotFx(0);
    CHECK_EQ(tuneOn[0], 0);
    CHECK_EQ(places[0], 2);
    CHECK_EQ(values[0][2], values[1][2]);

    begin();
    press(2, 3);
    performance.pasteSlotFx(2);
    CHECK_EQ(globalOn, 0);

    begin();
    performance.copySlotFx(0);
    press(0, 2);
    performance.pasteSlotFx(0); // on itself
    CHECK_EQ(tuneOn[0], 0);
    CHECK_EQ(places[0], 1);
    CHECK_EQ(values[0][2], 20);
}

TEST("a value from MIDI CC survives leaving and entering the mode")
{
    begin();
    values[1][0] = -77; // what is behind the values of slot 0
    performance.setCCValue(127, 0);
    performance.setSelectedRow(0, 4);
    performance.loadCCValuesOnAffectedTracks(0);
    CHECK_EQ(tuneOn[0], 100);
    performance.loadSelectedValuesToTempValues();
    performance.toggleTrackState(3);
    CHECK_EQ(tuneOn[3], 100);
}

TEST("another FX does not keep the CC value of the one before")
{
    begin();
    performance.setCCValue(127, 0);
    CHECK_STR(shown(0, 4), "100");
    performance.changeSlotFx(0, 1);
    CHECK_STR(shown(0, 4), "---");
    CHECK_STR(shown(0, 1), "---"); // the rows can be seen again
}

TEST("swapped slots take their state with them")
{
    begin();
    press(0, 2);
    performance.swapSlotFx(0, 1);
    CHECK_EQ(places[1], 1);
    CHECK_EQ(rows[1], 2);
    CHECK_EQ(rows[0], 0);
    CHECK_EQ(tuneOn[0], 20);
}

TEST("tracks that the project hides are let go")
{
    begin();
    performance.setTrackState(9, 1);
    press(1, 1);
    performance.disarmHiddenTracks(8);
    CHECK_EQ(volumeOn[9], 0);
    CHECK_EQ(performance.getTrackState(9), 0);
    CHECK_EQ(volumeOn[0], 11);
}
