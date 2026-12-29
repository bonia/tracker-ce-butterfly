#include "stretchMethods.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#ifdef PLATFORM_IMX
#include "cr_section_macros.h"
#define STRETCH_WORK_MEMORY __NOINIT(EXTERNAL_RAM)
#else
// Original Tracker has no cache for the external RAM, so the inner loop works in internal RAM
#define STRETCH_WORK_MEMORY
#endif

//******************* GRAINS

void GrainReader::init(const int16_t* input,
                       uint32_t inSamples,
                       uint32_t outSamples,
                       uint32_t grainSize)
{
    grainSize = std::max<uint32_t>(grainSize, 16);
    this->input = input;
    this->inSamples = inSamples;
    this->outSamples = outSamples;
    overlap = grainSize / 5;
    hop = grainSize - overlap;
    flat = hop - overlap;
    skip = outSamples > 0 ? (uint64_t)hop * inSamples / outSamples : 0;
    placed = nullptr;
    placedCount = 0;
}

void GrainReader::setPlaced(const Grain* placed, uint32_t count)
{
    this->placed = placed;
    placedCount = count;
}

uint32_t GrainReader::getStart(uint32_t grain) const
{
    const uint32_t begin = grain * hop;
    const uint32_t used = std::min(hop, outSamples > begin ? outSamples - begin : 0);
    return std::min(grain * skip, inSamples > used ? inSamples - used : 0);
}

int32_t GrainReader::inputAt(uint32_t index) const
{
    return index < inSamples ? input[index] : 0;
}

void GrainReader::readPlaced(int16_t* destination, uint32_t from, uint32_t count) const
{
    const uint32_t end = from + count;
    const Grain* const last = placed + placedCount - 1;
    // the last grain that begins at or before from
    const Grain* grain =
      std::upper_bound(placed,
                       placed + placedCount,
                       from,
                       [](uint32_t position, const Grain& g) { return position < g.begin; }) -
      1;
    for (; from < end; grain++)
    {
        const uint32_t grainEnd = grain < last ? grain[1].begin : outSamples;
        const uint32_t overlap = grain < last ? grain[1].overlap : 0;
        const uint32_t fadeBegin = std::min(end, grainEnd - overlap);
        const uint32_t to = std::min(end, grainEnd);
        const uint32_t offset = grain->start - grain->begin;
        for (; from < fadeBegin; from++)
        {
            *destination++ = inputAt(from + offset);
        }
        if (from < to)
        {
            const uint32_t nextOffset = grain[1].start - grain[1].begin;
            const float fadeStep = 1.0f / overlap;
            for (; from < to; from++)
            {
                const int32_t previous = inputAt(from + offset);
                const int32_t next = inputAt(from + nextOffset);
                const float fade = (from - (grainEnd - overlap)) * fadeStep;
                *destination++ = previous + (int32_t)((next - previous) * fade);
            }
        }
    }
}

void GrainReader::read(int16_t* destination, uint32_t from, uint32_t count) const
{
    if (placedCount > 0)
    {
        readPlaced(destination, from, count);
        return;
    }
    const uint32_t end = from + count;
    const float fadeStep = 1.0f / overlap;
    while (from < end)
    {
        const uint32_t grain = from / hop;
        const uint32_t start = getStart(grain);
        const uint32_t nextStart = getStart(grain + 1);
        const uint32_t hopEnd = std::min(end, (grain + 1) * hop);
        uint32_t i = from - grain * hop;

        for (; from < hopEnd && i < flat; i++, from++)
        {
            *destination++ = inputAt(start + i);
        }
        for (; from < hopEnd; i++, from++)
        {
            // the next grain fades in, so that it is at full level when its own hop begins.
            // Index wraps to a large number (silence) if that is before the input
            const int32_t previous = inputAt(start + i);
            const int32_t next = inputAt(nextStart + i - hop);
            *destination++ = previous + (int32_t)((next - previous) * ((i - flat) * fadeStep));
        }
    }
}

void GrainStretch::init(int16_t* output, const GrainReader& grains, uint32_t outSamples)
{
    this->grains = grains;
    this->output = output;
    this->outSamples = outSamples;
    position = 0;
}

uint32_t GrainStretch::process(uint32_t maxSamples)
{
    const uint32_t count = std::min(maxSamples, outSamples - position);
    grains.read(output + position, position, count);
    position += count;
    return count;
}

//******************* RE-PITCH

namespace
{
using RepitchKernel::kWindowSize;

constexpr int32_t kPhases = 64;        // table steps per input sample, must be a power of 2
constexpr int32_t kPhaseBits = 6;      // log2(kPhases)
constexpr int32_t kMaxReach = 32;      // input samples used on each side
constexpr float kZeroCrossings = 16.0f;
constexpr int32_t kKernelBits = 14;

// One side of the windowed sinc. Built in init(), both channels use the same one.
STRETCH_WORK_MEMORY int16_t kernel[kMaxReach * kPhases + 1];
// Part of the input which is being read
STRETCH_WORK_MEMORY int16_t window[kWindowSize];

void buildKernel(float cutoff, int32_t reach)
{
    const float pi = 3.14159265f;
    const auto value = [=](int32_t i)
    {
        const float x = (float)i / kPhases;
        const float y = pi * x * cutoff;
        const float fade = cosf(0.5f * pi * x / reach);
        return (i == 0 ? 1.0f : sinf(y) / y) * fade * fade;
    };

    // keep the level: weights used for one output sample add up to 1
    float sum = value(0);
    for (int32_t k = 1; k < reach; k++)
    {
        sum += 2.0f * value(k * kPhases);
    }

    const float scale = (1 << kKernelBits) / sum;
    for (int32_t i = 0; i < reach * kPhases; i++)
    {
        kernel[i] = (int16_t)lroundf(value(i) * scale);
    }
    kernel[reach * kPhases] = 0;
}
}

int32_t RepitchKernel::build(float speed)
{
    // when the sample gets shorter, remove frequencies that would fold back
    const float cutoff = 0.97f * std::min(1.0f, 1.0f / std::max(speed, 0.001f));
    const int32_t reach = std::min<int32_t>(kMaxReach, (int32_t)ceilf(kZeroCrossings / cutoff));
    buildKernel(cutoff, reach);
    return reach;
}

float RepitchKernel::read(const int16_t* sample, uint32_t fraction, int32_t reach)
{
    const int32_t phase = fraction >> (32 - kPhaseBits);
    const float blend = (float)(fraction << kPhaseBits) * (1.0f / 4294967296.0f);

    // result for this table step and for the next one
    int32_t sum = 0;
    int32_t sumNext = 0;
    const int16_t* left = sample;
    const int16_t* right = sample + 1;
    const int16_t* leftKernel = kernel + phase;
    const int16_t* rightKernel = kernel + kPhases - phase;
    for (int32_t k = 0; k < reach; k++)
    {
        const int32_t l = *left--;
        const int32_t r = *right++;
        sum += l * leftKernel[0] + r * rightKernel[0];
        sumNext += l * leftKernel[1] + r * rightKernel[-1];
        leftKernel += kPhases;
        rightKernel += kPhases;
    }

    const float mixed = (float)sum + ((float)sumNext - (float)sum) * blend;
    return mixed * (1.0f / (1 << kKernelBits));
}

int16_t* RepitchKernel::getWindow()
{
    return window;
}

void RepitchStretch::init(int16_t* output,
                          const int16_t* input,
                          uint32_t inSamples,
                          uint32_t outSamples)
{
    this->output = output;
    this->input = input;
    this->inSamples = inSamples;
    this->outSamples = outSamples;
    position = 0;
    source = 0;
    step = outSamples > 0 ? ((uint64_t)inSamples << 32) / outSamples : 0;

    reach = RepitchKernel::build(outSamples > 0 ? (float)inSamples / outSamples : 1.0f);
}

void RepitchStretch::init(int16_t* output,
                          const GrainReader& grains,
                          uint32_t stretched,
                          uint32_t outSamples)
{
    this->grains = grains;
    init(output, nullptr, stretched, outSamples);
}

uint32_t RepitchStretch::process(uint32_t maxSamples)
{
    const uint32_t end = position + std::min(maxSamples, outSamples - position);
    const uint32_t begin = position;

    while (position < end)
    {
        // load the input around the current position, silence outside of it
        const int32_t first = (int32_t)(source >> 32) - reach + 1;
        const int32_t from = std::max<int32_t>(first, 0);
        const int32_t to = std::min<int32_t>(first + kWindowSize, inSamples);
        memset(window, 0, sizeof(window));
        if (from < to && input == nullptr)
        {
            grains.read(window + (from - first), from, to - from);
        }
        else if (from < to)
        {
            memcpy(window + (from - first), input + from, (to - from) * sizeof(int16_t));
        }

        while (position < end)
        {
            const int32_t center = (int32_t)(source >> 32) - first;
            if (center + reach >= kWindowSize)
            {
                break;
            }

            const int32_t result =
              (int32_t)lroundf(RepitchKernel::read(window + center, (uint32_t)source, reach));
            output[position++] = std::max<int32_t>(INT16_MIN, std::min<int32_t>(INT16_MAX, result));
            source += step;
        }
    }

    return end - begin;
}

//******************* AMIGA

void AmigaStretch::init(int16_t* output,
                        const int16_t* input,
                        uint32_t inSamples,
                        uint32_t outSamples,
                        float rate,
                        uint32_t grainSize)
{
    this->output = output;
    this->input = input;
    this->inSamples = inSamples;
    this->outSamples = outSamples;
    position = 0;

    // 1280, 64 and 928 samples in the measured grains
    hop = std::max<uint32_t>(grainSize, 40);
    fadeStart = hop / 20;
    fadeEnd = hop * 29 / 40;

    const float speed = 44100.0f / rate;
    period = (uint64_t)(speed * 65536.0f) << 16;
    reach = RepitchKernel::build(speed);
}

// Grains are spaced so that the last one ends together with the input.
uint32_t AmigaStretch::grainSource(uint32_t grain) const
{
    if (inSamples <= hop || outSamples <= hop)
    {
        return 0;
    }
    const uint32_t range = outSamples - hop;
    return ((uint64_t)(inSamples - hop) * hop * grain + range / 2) / range;
}

// count is up to kBlock
void AmigaStretch::readReduced(int16_t* destination, uint32_t from, uint32_t count) const
{
    uint32_t index = ((uint64_t)from << 32) / period;
    uint64_t center = index * period;

    // load the input that is needed, silence outside of it
    int16_t* window = RepitchKernel::getWindow();
    const int32_t first = (int32_t)(center >> 32) - reach + 1;
    const int32_t last = (int32_t)(from + count) + reach + 1;
    const int32_t begin = std::max<int32_t>(first, 0);
    const int32_t end = std::min<int32_t>(last, inSamples);
    memset(window, 0, (last - first) * sizeof(int16_t));
    if (begin < end)
    {
        memcpy(window + (begin - first), input + begin, (end - begin) * sizeof(int16_t));
    }

    const uint32_t to = from + count;
    while (from < to)
    {
        const float value = RepitchKernel::read(
          window + ((int32_t)(center >> 32) - first), (uint32_t)center, reach);
        const int32_t reduced =
          std::max<int32_t>(-128, std::min<int32_t>(127, lroundf(value * (1.0f / 256.0f))));
        center += period;
        // first sample at or after the next value
        const uint32_t next = std::min<uint32_t>(to, (center + 0xffffffffu) >> 32);
        for (; from < next; from++)
        {
            *destination++ = reduced * 256;
        }
    }
}

uint32_t AmigaStretch::process(uint32_t maxSamples)
{
    const int32_t fadeLength = fadeEnd - fadeStart;
    const uint32_t end = position + std::min(maxSamples, outSamples - position);
    const uint32_t begin = position;
    int16_t current[kBlock];
    int16_t previous[kBlock];

    while (position < end)
    {
        const uint32_t grain = position / hop;
        const uint32_t from = position - grain * hop;
        uint32_t count = std::min(std::min(end - position, hop - from), kBlock);
        const bool isFading = grain > 0 && from < fadeEnd;
        if (isFading)
        {
            count = std::min(count, fadeEnd - from);
            readReduced(previous, grainSource(grain - 1) + hop + from, count);
        }
        readReduced(current, grainSource(grain) + from, count);

        for (uint32_t i = 0; i < count; i++, position++)
        {
            int32_t value = current[i];
            if (isFading)
            {
                const int32_t fade = from + i > fadeStart ? from + i - fadeStart : 0;
                value = previous[i] + (value - previous[i]) * fade / fadeLength;
            }
            output[position] = value;
        }
    }

    return end - begin;
}
