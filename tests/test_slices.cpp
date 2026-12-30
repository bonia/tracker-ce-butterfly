#include "mtSliceDetector.h"

#include "VoiceStreamManager.h"
#include "check.h"

#include <cmath>
#include <cstdlib>

namespace
{
std::vector<int16_t> sample;

struct Slices
{
    int count;
    uint16_t position[MAX_SLICE_NUMBER + 1];
};

Slices detect(bool streamed)
{
    Slices out{};
    uint8_t count = 77;
    sliceDetector.start(
      streamed ? nullptr : sample.data(), sample.size(), out.position, &count, streamed ? 0 : -1);
    for (int i = 0; i < 100000 && sliceDetector.getState(); i++)
        sliceDetector.update();
    CHECK_EQ(sliceDetector.getState(), 0);
    out.count = count;
    return out;
}
} // namespace

bool VoiceStreamManager::readInstrumentFramesBlocking(
  int, int, uint32_t start, uint32_t count, int16_t* out)
{
    for (uint32_t i = 0; i < count; i++)
        out[i] = start + i < sample.size() ? sample[start + i] : 0;
    return true;
}

TEST("every hit is found near its start, also when it is read from the card")
{
    for (int gap : { 22050, 44100 })
        for (float level : { 1.0f, 0.5f })
        {
            srand(1);
            sample.assign(44100 * 8, 0);
            for (size_t i = 0; i < sample.size(); i++)
            {
                const int k = i % gap;
                sample[i] = level * 30000 *
                            (exp(-k / 2500.0) * sin(k * 0.06) * 0.9 + 0.03 * (rand() % 2001 - 1000) / 1000.0);
            }
            const int hits = (sample.size() + gap - 1) / gap;
            const Slices found = detect(false);
            CHECK_EQ(found.count, hits);
            for (int i = 0; i < std::min(found.count, hits); i++)
            {
                const double at = found.position[i] / 65535.0 * sample.size();
                CHECK(std::abs(at - i * gap) < 1500);
            }
            const Slices streamed = detect(true);
            CHECK_EQ(streamed.count, found.count);
            CHECK(memcmp(streamed.position, found.position, 2 * found.count) == 0);
        }
}

TEST("any length ends, with positions in order")
{
    for (int length : { 1, 500, 2048, 9000, 10239, 10240, 10241, 12000, 12288 })
    {
        srand(length);
        sample.resize(length);
        for (int16_t& s : sample)
            s = rand();
        const Slices found = detect(false);
        CHECK(found.count >= 0 && found.count <= MAX_SLICE_NUMBER);
        for (int i = 1; i < found.count; i++)
            CHECK(found.position[i] > found.position[i - 1]);
        CHECK_EQ(detect(true).count, found.count);
    }
}
