#include "mtSampleEditorEngine.h"
#include "mtEffect.h"
#include "mtEffectAmplifier.h"
#include "mtEffectBitcrusher.h"
#include "mtEffectChorus.h"
#include "mtEffectCompresor.h"
#include "mtEffectCut.h"
#include "mtEffectDelay.h"
#include "mtEffectEQ.h"
#include "mtEffectFadeIn.h"
#include "mtEffectFadeOut.h"
#include "mtEffectFlanger.h"
#include "mtEffectLimiter.h"
#include "mtEffectNormalizer.h"
#include "mtEffectOverdrive.h"
#include "mtEffectReverse.h"
#include "mtEffectTimestretch.h"
#include "mtEffectWavetableSmoother.h"
#include "mtEffectModular.h"

mtEffect* sampleEditorEffect[editorEffectMax] = { &sampleEditorNormalizer,
                                                  &sampleEditorCut,
                                                  &sampleEditorReverse,
                                                  &sampleEditorAmplifier,
                                                  &sampleEditorOverdrive,
                                                  &sampleEditorDelay,
                                                  &sampleEditorBitcrusher,
                                                  &sampleEditorChorus,
                                                  &sampleEditorFlanger,
                                                  &sampleEditorEQ,
                                                  &sampleEditorLimiter,
                                                  &sampleEditorCompresor,
                                                  &sampleEditorWavetableSmoother,
                                                  &sampleEditorTimestretchBeat,
                                                  &sampleEditorTimestretchNote,
                                                  &sampleEditorFadeIn,
                                                  &sampleEditorFadeOut,
                                                  &sampleEditorModular };

//******************************DELAY

namespace delayParams
{
const char* const labelText[2] = { (const char* const)"Feedback", (const char* const)"Time" };
float upConstrain[2] = { 0.95f, 5000.0f };
float downConstrain[2] = { 0.01f, 1.0f };
float changeStep[2] = { 0.01f, 5.0f };
float displayMult[2] = { 100.0f, 1.0f };
const char* const afterValueText[2] = { (const char* const)" %", (const char* const)" ms" };
const char displayType[2] = { 'd', 'd' };
}

namespace bitcrusherParams
{
const char* const labelText[2] = { (const char* const)"Bits", (const char* const)"Rate" };
float upConstrain[2] = { 16.0f, 44100.0f };
float downConstrain[2] = { 1.0f, 500.0f };
float changeStep[2] = { 1.0f, 100.0f };
float displayMult[2] = { 1.0f, 1.0f };
const char* const afterValueText[2] = { nullptr, (const char* const)" Hz" };
const char displayType[2] = { 'd', 'd' };
}

namespace amplifierParams
{
const char* const labelText[1] = { (const char* const)"Amplifier" };
float upConstrain[1] = { 5.0f };
float downConstrain[1] = { 0.01f };
float changeStep[1] = { 0.01f };
float displayMult[1] = { 1.0f };
const char* const afterValueText[1] = { nullptr };
const char displayType[1] = { 'f' };
}

namespace overdriveParams
{
const char* const labelText[2] = { (const char* const)"Gain", (const char* const)"Type" };
float upConstrain[2] = { 5.0f, 2.0f };
float downConstrain[2] = { 0.01f, 0.0f };
float changeStep[2] = { 0.01f, 1.0f };
float displayMult[2] = { 1.0f, 1.0f };
const char* const afterValueText[2] = { nullptr, nullptr };
const char displayType[2] = { 'f', 'd' };
}

namespace timestretchBeatParams
{
// Pitch is shown for the grain methods and Complex, Grain (in steps) only for the grain methods
const char* const labelText[5] = { (const char* const)"Tempo",
                                   (const char* const)"Steps",
                                   (const char* const)"Method",
                                   (const char* const)"Pitch",
                                   (const char* const)"Grain" };
float upConstrain[5] = { 800.0f, 64.0f, kMethodCount - 1, 12.0f, 2.5f };
float downConstrain[5] = { 40.0f, 1.0f, 0.0f, -12.0f, 0.25f };
float changeStep[5] = { 1.0f, 1.0f, 1.0f, 1.0f, 0.25f };
float displayMult[5] = { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f };
const char* const afterValueText[5] = { " BPM", nullptr, nullptr, " st", nullptr };
const char displayType[5] = { 'd', 'd', 'l', 'd', 'f' };

char* methodNames[kMethodCount] = {
    (char*)"Re-Pitch", (char*)"Amiga", (char*)"Grain", (char*)"Smooth", (char*)"Complex"
};

// sample rates of the notes C-2 to B-3 on a PAL Amiga
static const uint16_t amigaPeriods[kAmigaRateCount] = {
    428, 404, 381, 360, 339, 320, 302, 285, 269, 254, 240, 226,
    214, 202, 190, 180, 170, 160, 151, 143, 135, 127, 120, 113
};
char* amigaRateNames[kAmigaRateCount] = {
    (char*)"8287 Hz", (char*)"8779 Hz", (char*)"9309 Hz", (char*)"9852 Hz",
    (char*)"10463 Hz", (char*)"11084 Hz", (char*)"11745 Hz", (char*)"12445 Hz",
    (char*)"13185 Hz", (char*)"13964 Hz", (char*)"14779 Hz", (char*)"15694 Hz",
    (char*)"16574 Hz", (char*)"17559 Hz", (char*)"18668 Hz", (char*)"19705 Hz",
    (char*)"20864 Hz", (char*)"22168 Hz", (char*)"23489 Hz", (char*)"24803 Hz",
    (char*)"26273 Hz", (char*)"27928 Hz", (char*)"29557 Hz", (char*)"31388 Hz"
};
float getAmigaRate(uint8_t idx)
{
    return 3546895.0f / amigaPeriods[idx < kAmigaRateCount ? idx : kAmigaRateCount - 1];
}

const char* const amigaLabelText[5] = { labelText[0], labelText[1], labelText[2], "Rate", "Cycle" };
float amigaUpConstrain[5] = { 800.0f, 64.0f, kMethodCount - 1, kAmigaRateCount - 1, 200.0f };
float amigaDownConstrain[5] = { 40.0f, 1.0f, 0.0f, 0.0f, 5.0f };
float amigaChangeStep[5] = { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f };
const char* const amigaAfterValueText[5] = { " BPM", nullptr, nullptr, nullptr, " ms" };
const char amigaDisplayType[5] = { 'd', 'd', 'l', 'l', 'd' };
}

namespace timestretchNoteParams
{
const char* const labelText[2] = { (const char* const)"Length", (const char* const)"Granule" };
float upConstrain[2] = { 8.0f, 1000.0f };
float downConstrain[2] = { 0.1f, 10.0f };
float changeStep[2] = { 0.01f, 1.0f };
float displayMult[2] = { 1.0f, 1.0f };
const char* const afterValueText[2] = { " s", " ms" };
const char displayType[2] = { 'f', 'd' };
}

namespace chorusParams
{
const char* const labelText[2] = { (const char* const)"Length", (const char* const)"Voices" };
float upConstrain[2] = { 4096.0f, 8.0f };
float downConstrain[2] = { 128.0f, 1.0f };
float changeStep[2] = { 128.0f, 1.0f };
float displayMult[2] = { 1.0f / 44.1f, 1.0f };
const char* const afterValueText[2] = { " ms", nullptr };
const char displayType[2] = { 'd', 'd' };
}

namespace flangerParams
{
const char* const labelText[4] = { (const char* const)"Length",
                                   (const char* const)"Offset",
                                   (const char* const)"Depth",
                                   (const char* const)"Rate" };
float upConstrain[4] = { 4096.0f, 100.0f, 8.0f, 5.0f };
float downConstrain[4] = { 128.0f, 1.0f, 1.0f, 0.1f };
float changeStep[4] = { 128.0f, 1.0f, 1.0f, 0.1f };
float displayMult[4] = { 1.0f / 44.1f, 1.0f, 1.0f, 1.0f };

const char* const afterValueText[4] = { (const char* const)" ms",
                                        (const char* const)" %",
                                        nullptr,
                                        (const char* const)" Hz" };
const char displayType[4] = { 'd', 'd', 'd', 'f' };
}

namespace eqParams
{
const char* const labelText[9] = { (const char* const)"Low",       (const char* const)"Low freq",
                                   (const char* const)"Low Width", (const char* const)"Mid",
                                   (const char* const)"Mid freq",  (const char* const)"Mid Width",
                                   (const char* const)"High",      (const char* const)"High freq",
                                   (const char* const)"High Width" };
float upConstrain[9] = { 12.0f, 200.0f, 5.0f, 12.0f, 8000.0f, 5.0f, 12.0f, 20000.0f, 5.0f };
float downConstrain[9] = { -12.0f, 10.0f, 0.5f, -12.0f, 100.0f, 0.5f, -12.0f, 8000.0f, 0.5f };
float changeStep[9] = { 0.05f, 1.0f, 0.05f, 0.05f, 10.0f, 0.05f, 0.05f, 100.0f, 0.05f };
float displayMult[9] = { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f };

const char* const afterValueText[9] = { " dB", " Hz", "", " dB", " Hz", "", " dB", " Hz", "" };
const char displayType[9] = { 'f', 'd', 'f', 'f', 'd', 'f', 'f', 'd', 'f' };
}

namespace limiterParams
{
const char* const labelText[3] = { (const char* const)"Threshold",
                                   (const char* const)"Attack",
                                   (const char* const)"Release" };

float upConstrain[3] = { 0.0f, 10.0f, 2000.0f };
float downConstrain[3] = { -60.0f, 0.3f, 1.0f };

float changeStep[3] = { 1, 0.1f, 1 };
float displayMult[3] = { 1, 1, 1 };

const char* const afterValueText[3] = { (const char* const)" dB",
                                        (const char* const)" ms",
                                        (const char* const)" ms" };

const char displayType[3] = { 'd', 'f', 'd' };
}

namespace compressorParams
{
const char* const labelText[4] = {
    (const char* const)"Threshold",
    (const char* const)"Ratio",
    (const char* const)"Attack",
    (const char* const)"Release",
};
float upConstrain[4] = { 0.0f, 50.0f, 100.0f, 2000.0f };
float downConstrain[4] = { -60.0f, 1.0f, 0.3f, 1.0f };

float changeStep[4] = { 1, 0.5f, 0.1f, 1 };
float displayMult[4] = { 1, 1, 1, 1 };

const char* const afterValueText[4] = { (const char* const)" dB",
                                        nullptr,
                                        (const char* const)" ms",
                                        (const char* const)" ms" };

const char displayType[4] = { 'd', 'f', 'f', 'd' };
}

namespace wavetableSmootherParams
{
const char* const labelText[2] = {
    (const char* const)"Window Num",
    (const char* const)"Window Len",
};
float upConstrain[2] = { 256.0f, 2048.0f };
float downConstrain[2] = { 1.0f, 1.0f };
float changeStep[2] = { 1.0f, 1.0f };
float displayMult[2] = { 1.0f, 1.0f };
const char* const afterValueText[2] = { nullptr, nullptr };
const char displayType[2] = { 'd', 'd' };
}

namespace normalizerParams
{
const char* const labelText[1] = { (const char* const)"Level" };
float upConstrain[1] = { 100.0f };
float downConstrain[1] = { 0.0f };
float changeStep[1] = { 1.0f };
float displayMult[1] = { 1.0f };

const char* const afterValueText[1] = {
    "%",
};
const char displayType[1] = { 'd' };
}
