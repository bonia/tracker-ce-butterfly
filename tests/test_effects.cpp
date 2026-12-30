#include "mtSampleEditorEngine.h"

#include "check.h"
#include "core/interfacePopups.h"
#include "fake_platform.h"
#include "mtEffectChorus.h"
#include "mtEffectCompresor.h"
#include "mtEffectDelay.h"
#include "mtEffectEQ.h"
#include "mtEffectFadeOut.h"
#include "mtEffectFlanger.h"
#include "mtEffectLimiter.h"
#include "mtEffectNormalizer.h"
#include "mtEffectOverdrive.h"
#include "mtEffectReverse.h"
#include "mtEffectTimestretch.h"
#include "mtEffectWavetableSmoother.h"
#include "ptfx_loader.h"

#include <cmath>
#include <functional>

strMtProject mtProject;
static int16_t effectMemory[4 * EDIT_BUFF_SIZE];
static int16_t sampleMemory[8000000];
int16_t* externalRamEffectsBuff = effectMemory;
int16_t* externalRamSampleMemoryBegin = sampleMemory;
alignas(16) static uint8_t pluginMemory[384 * 1024];
void* PtfxLoader::getScratchBuffer() { return pluginMemory; }
uint32_t PtfxLoader::getMaxScratchSize() { return sizeof(pluginMemory); }
void InterfacePopups::show(uint8_t, const char*, uint8_t) {}
void InterfacePopups::show(uint8_t, const char*, const char*, uint8_t) {}

// Part of the ARM math library: 0 to 32767 is one turn
extern int16_t sin_q15(int16_t value);
int16_t sin_q15(int16_t value) { return lround(32767 * sin(2 * M_PI * value / 32768)); }

namespace
{
using Samples = std::vector<int16_t>;
using Channel = mtEffect::Channel;
Samples inLeft, inRight;

void load(mtEffect& effect, int length, std::function<int(int)> left, std::function<int(int)> right = nullptr)
{
    inLeft.resize(length);
    inRight.resize(length);
    for (int i = 0; i < length; i++)
    {
        inLeft[i] = left(i);
        inRight[i] = right ? right(i) : left(i);
    }
    mtProject.instrument[0].isActive = 1;
    mtProject.instrument[0].sample.length = length;
    mtProject.sampleMemory[0].isStereo = true;
    mtProject.sampleMemory[0].isStreamed = false;
    mtProject.sampleMemory[0].address[0] = inLeft.data();
    mtProject.sampleMemory[0].address[1] = inRight.data();
    for (int i = 0; i < 4 * EDIT_BUFF_SIZE; i += 7) // what an effect before may have left
        effectMemory[i] = -9999;
    effect.clearLoadedData();
    effect.startLoad(0);
    while (effect.getLoadingState())
        effect.update();
    effect.changeSelectionRange(0, MAX_16BIT);
}

bool run(mtEffect& effect, std::initializer_list<float> parameters)
{
    int idx = 0;
    for (float value : parameters)
        effect.setParameter(value, idx++);
    if (!effect.processSelection())
        return false;
    for (int i = 0; i < 1000000 && effect.getProcessingSelectionState(); i++)
        effect.update();
    return effect.isDataProcessed();
}

Samples preview(mtEffect& effect, Channel channel = Channel::kLeft)
{
    const int16_t* begin = effect.getSampleAddresToPreview(channel);
    return { begin, begin + effect.getSampleLengthToPreview() };
}
Samples applied(mtEffect& effect)
{
    effect.apply();
    const int16_t* begin = effect.getAddresToPolyphonicPlay(Channel::kLeft);
    return { begin, begin + effect.getLengthToPolyphonicPlay() };
}

double rms(const Samples& samples, size_t from = 0, size_t to = SIZE_MAX)
{
    double sum = 0;
    to = std::min(to, samples.size());
    for (size_t i = from; i < to; i++)
        sum += static_cast<double>(samples[i]) * samples[i];
    return sqrt(sum / (to - from));
}
std::function<int(int)> sine(double level, double hz)
{
    return [=](int i) { return static_cast<int>(level * sin(2 * M_PI * hz * i / 44100)); };
}
int count(const Samples& samples, int low, int high)
{
    int n = 0;
    for (int s : samples)
        n += s >= low && s <= high;
    return n;
}
} // namespace

TEST("stretching a part changes its length as announced and nothing around it")
{
    using namespace timestretchBeatParams;
    for (int method = 0; method < kMethodCount; method++)
    {
        const bool amiga = method == kMethodAmiga;
        auto& effect = sampleEditorTimestretchBeat;
        load(effect, 80000, [](int i) { return i < 20000 ? 1000 : i < 60000 ? 2000 : 3000; });
        effect.changeSelectionRange(16384, 49151);
        CHECK(run(effect, { 120, 8, static_cast<float>(method), amiga ? 17.f : 0.f, amiga ? 27.f : 1.f }));
        const uint32_t expected = effect.getExpectedProcessedSampleLength();
        const Samples out = applied(effect);
        CHECK_EQ(out.size(), size_t{ expected });
        CHECK(std::abs(count(out, 999, 1001) - 20000) < 100);
        CHECK(std::abs(count(out, 2999, 3001) - 20000) < 100);
        // a constant level is not a sound, and Complex does not keep it
        if (method != kMethodComplex)
            CHECK(count(out, -40000, 900) + count(out, 3100, 40000) < 100);
    }
}

TEST("stretching keeps the level of a sound")
{
    using namespace timestretchBeatParams;
    for (int method = 0; method < kMethodCount; method++)
    {
        if (method == kMethodAmiga)
            continue; // its sound is meant to be rough
        auto& effect = sampleEditorTimestretchBeat;
        load(effect, 60000, sine(12000, 300));
        CHECK(run(effect, { 120, 8, static_cast<float>(method), 0, 1 }));
        const Samples out = preview(effect);
        CHECK(out.size() > 40000);
        const double level = rms(out, 5000, out.size() - 5000) / rms(inLeft);
        if (!(level > 0.7 && level < 1.2))
        {
            printf("    method %d: level %.2f\n", method, level);
            CHECK(level > 0.7 && level < 1.2);
        }
    }
}

TEST("reverse")
{
    auto& effect = sampleEditorReverse;
    load(effect, 1000, [](int i) { return i + 1; });
    CHECK(run(effect, {}));
    const Samples out = preview(effect);
    CHECK_EQ(out.size(), size_t{ 1000 });
    for (int i = 0; i < 1000; i++)
        CHECK_EQ(out[i], 1000 - i);
}

TEST("compressor and limiter")
{
    // ratio 1 changes nothing
    load(sampleEditorCompresor, 20000, [](int i) { return i < 10 ? 0 : 8000 * sin(i * 0.05); });
    CHECK(run(sampleEditorCompresor, { -12, 1, 10, 50 }));
    CHECK(std::abs(rms(preview(sampleEditorCompresor), 5000) / rms(inLeft, 5000) - 1) < 0.02);

    load(sampleEditorLimiter, 44100, sine(30000, 350));
    CHECK(run(sampleEditorLimiter, { -20, 3, 300 }));
    const Samples first = preview(sampleEditorLimiter);
    CHECK(rms(first, 20000) < rms(inLeft) / 3);
    sampleEditorLimiter.clearProcessedData();
    CHECK(run(sampleEditorLimiter, { -20, 3, 300 }));
    CHECK(preview(sampleEditorLimiter) == first); // the second time is the same

    load(sampleEditorLimiter, 44100, sine(300, 350));
    CHECK(run(sampleEditorLimiter, { -20, 3, 300 }));
    CHECK(std::abs(rms(preview(sampleEditorLimiter), 20000) / rms(inLeft, 20000) - 1) < 0.05);
}

TEST("equalizer: no gain changes nothing, a small gain is a small change")
{
    for (float gain : { 0.0f, 0.95f, 1.0f, 1.05f, 6.0f })
    {
        load(sampleEditorEQ, 44100, sine(8000, 1000));
        CHECK(run(sampleEditorEQ, { 0, 100, 1, gain, 1000, 1, 0, 12000, 1 }));
        // the levels from 0 to 12 stand for 1 to 4 times as loud
        const double change = rms(preview(sampleEditorEQ), 10000) / rms(inLeft, 10000);
        CHECK(std::abs(change - (1 + gain / 4)) < 0.03);
    }
}

TEST("delay: echoes at the right time, each weaker, and the length that was announced")
{
    auto& effect = sampleEditorDelay;
    load(effect, 1000, [](int i) { return i == 0 ? 10000 : 0; });
    CHECK(run(effect, { 0.5f, 100 }));
    const Samples out = preview(effect);
    CHECK_EQ(out.size(), size_t{ effect.getExpectedProcessedSampleLength() });
    CHECK(out.size() > 4410 * 3);
    std::vector<int> echoes;
    for (size_t i = 0; i < out.size(); i++)
        if (out[i] != 0)
        {
            CHECK_EQ(i % 4410, size_t{ 0 });
            echoes.push_back(out[i]);
        }
    CHECK(echoes.size() >= 3);
    for (size_t i = 1; i < echoes.size(); i++)
        CHECK(std::abs(echoes[i]) < std::abs(echoes[i - 1]));

    load(effect, 40000, [](int i) { return i < 10000 ? 100 : i < 20000 ? 0 : 300; });
    effect.changeSelectionRange(0, 32768);
    CHECK(run(effect, { 0.5f, 100 }));
    CHECK(std::abs(count(applied(effect), 300, 300) - 20000) < 10); // the rest is still there
}

TEST("normalizer keeps the balance of left and right, and leaves silence alone")
{
    auto& effect = sampleEditorNormalizer;
    load(effect, 10000, sine(16000, 350), sine(4000, 350));
    CHECK(run(effect, { 100 }));
    const Samples left = preview(effect), right = preview(effect, Channel::kRight);
    CHECK(*std::max_element(left.begin(), left.end()) > 32000);
    CHECK(std::abs(rms(left) / rms(right) - 4) < 0.05);

    load(effect, 5000, [](int) { return 0; });
    CHECK(run(effect, { 100 }));
    CHECK_EQ(rms(preview(effect)), 0.0);
}

TEST("fade out ends in silence at every length")
{
    for (int length : { 100, 5000, 441000, 900000 })
    {
        load(sampleEditorFadeOut, length, [](int) { return 32000; });
        CHECK(run(sampleEditorFadeOut, {}));
        const Samples out = preview(sampleEditorFadeOut);
        CHECK_EQ(out.size(), size_t(length));
        CHECK(std::abs(out.back()) < 400);
        CHECK(out[0] > 31000);
    }
}

TEST("flanger and chorus write every sample and none after the end")
{
    for (int length : { 100, 1000, 8192, 16384, 20001 })
        for (int kind = 0; kind < 2; kind++)
        {
            mtEffect& effect = kind == 0 ? static_cast<mtEffect&>(sampleEditorFlanger)
                                         : static_cast<mtEffect&>(sampleEditorChorus);
            load(effect, length, sine(8000, 350));
            CHECK(kind == 0 ? run(effect, { 4096, 100, 8, 5 }) : run(effect, { 4096, 8 }));
            const Samples out = preview(effect);
            CHECK_EQ(out.size(), size_t(length));
            CHECK_EQ(count(out, -9999, -9999), 0);
        }
}

TEST("smoothing a wavetable gives the wanted number of windows and keeps equal ones")
{
    auto& effect = sampleEditorWavetableSmoother;
    constexpr int kWindow = 256;
    load(effect, kWindow * 64, [](int i) { return (i % kWindow) * 100; });
    CHECK(run(effect, { 128, kWindow }));
    const Samples out = preview(effect);
    CHECK_EQ(out.size(), size_t{ 128 * kWindow });
    for (size_t i = 0; i < out.size(); i++)
        CHECK(std::abs(out[i] - static_cast<int>(i % kWindow) * 100) <= 2);

    load(effect, kWindow * 4, [](int i) { return i / kWindow * 1000; });
    CHECK(run(effect, { 16, kWindow }));
    const Samples steps = preview(effect);
    CHECK_EQ(steps[kWindow / 2], 0);
    CHECK(std::abs(steps[15 * kWindow + kWindow / 2] - 3000) < 10);
    for (int i = 1; i < 16; i++)
        CHECK(steps[i * kWindow + kWindow / 2] >= steps[(i - 1) * kWindow + kWindow / 2]);
}
