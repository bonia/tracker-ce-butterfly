#include "grainSearch.h"

#include <algorithm>
#include <cmath>

namespace
{
constexpr uint32_t kCoarseStep = 8;
constexpr uint32_t kWorkPerCall = 1000000; // multiplications
constexpr uint32_t kAttack = 1200;         // longest part of a hit that is not repeated

uint32_t getSearchRange(uint32_t grainSize)
{
    return grainSize / 6;
}
uint32_t getCoarseLength(uint32_t length)
{
    return (length + kCoarseStep - 1) / kCoarseStep;
}
}

uint32_t GrainSearch::getWorkSize(const GrainReader& grains)
{
    const uint32_t range = getSearchRange(grains.hop + grains.overlap) + 1;
    const uint32_t samples = grains.overlap + range + grains.overlap +
                             getCoarseLength(grains.overlap) + getCoarseLength(range) +
                             getCoarseLength(grains.overlap);
    return samples * sizeof(int16_t);
}

uint32_t GrainSearch::getMaxGrains(const GrainReader& grains, uint32_t edgeCount)
{
    // Parts are at least 1024 samples long, startPart() does not make grains shorter than this
    constexpr uint32_t kShortest = 1024 * 2 / 3 * 4 / 5;
    return grains.outSamples / std::min(grains.hop, kShortest) + 3 * edgeCount;
}

void GrainSearch::init(const GrainReader& grains,
                       const int16_t* left,
                       const int16_t* right,
                       const uint32_t* edges,
                       uint32_t edgeCount,
                       void* work,
                       GrainReader::Grain* placed)
{
    this->grains = grains;
    this->left = left;
    this->right = right;
    this->edges = edges;
    this->edgeCount = edgeCount;
    this->placed = placed;
    count = 0;

    const uint32_t range = getSearchRange(grains.hop + grains.overlap) + 1;
    pattern = (int16_t*)work;
    sound = pattern + grains.overlap;
    coarsePattern = sound + range + grains.overlap;
    coarseSound = coarsePattern + getCoarseLength(grains.overlap);

    part = 0;
    startPart();
}

uint32_t GrainSearch::toResult(uint32_t edge) const
{
    return ((uint64_t)edges[edge] * grains.outSamples + grains.inSamples / 2) / grains.inSamples;
}

void GrainSearch::startPart()
{
    const uint32_t length = edges[part + 1] - edges[part];
    partBegin = toResult(part);
    partEnd = toResult(part + 1);
    const uint32_t resultLength = partEnd - partBegin;
    attack = std::min(kAttack, length / 3);

    partGrains = std::max<uint32_t>(1, (resultLength + grains.hop - 1) / grains.hop);
    if (partGrains > 1 || resultLength > length)
    {
        // the later grains have to fit between the attack and the next hit, with their crossfade
        const uint32_t longest = std::max<uint32_t>(1, (length - attack) * 4 / 5);
        partGrains = std::max<uint32_t>(
          std::max<uint32_t>(2, partGrains), (resultLength + longest - 1) / longest);
        partGrains = std::max<uint32_t>(1, std::min(partGrains, resultLength));
    }
    partOverlap = std::min(grains.overlap, resultLength / partGrains / 4);
    grain = 0;
    step = Step::kLoad;
}

int32_t GrainSearch::inputAt(int32_t index) const
{
    return index >= 0 && (uint32_t)index < grains.inSamples ? (left[index] + right[index]) / 2 : 0;
}

int32_t GrainSearch::smoothInputAt(int32_t index) const
{
    int32_t sum = 0;
    for (int32_t i = index - (int32_t)kCoarseStep / 2; i < index + (int32_t)kCoarseStep / 2; i++)
    {
        sum += inputAt(i);
    }
    return sum / (int32_t)kCoarseStep;
}

// The middle of the crossfade counts most. Scaled to use the whole range of the numbers. Returns
// false for silence
template <typename Source>
bool GrainSearch::loadPattern(int16_t* pattern,
                              uint32_t length,
                              uint32_t distance,
                              Source source) const
{
    const auto weighted = [&](uint32_t i)
    {
        const uint32_t j = i * distance;
        return (float)source(j) * ((float)j * (float)(partOverlap - j));
    };
    float peak = 0.0f;
    for (uint32_t i = 0; i < length; i++)
    {
        const float value = weighted(i);
        peak = std::max(peak, value < 0.0f ? -value : value);
    }
    if (peak == 0.0f)
    {
        return false;
    }
    const float scale = 32767.0f / peak;
    for (uint32_t i = 0; i < length; i++)
    {
        pattern[i] = (int16_t)(weighted(i) * scale);
    }
    return true;
}

// Prepares the search for the current grain. Returns false when there is nothing to choose, the
// grain is ready then
bool GrainSearch::load()
{
    const uint32_t resultLength = partEnd - partBegin;
    begin = partBegin + (uint64_t)resultLength * grain / partGrains;
    if (grain == 0)
    {
        const uint32_t previous = count > 0 ? begin - placed[count - 1].begin : 0;
        placed[count] = { begin, edges[part], std::min(grains.overlap, previous / 2) };
        return false;
    }

    const uint32_t end = partBegin + (uint64_t)resultLength * (grain + 1) / partGrains;
    const uint32_t length = end - begin;
    // the first grain begins with the part and the last one ends with it
    const uint32_t lowest = edges[part] + attack + partOverlap;
    const uint32_t highest = std::max(lowest, edges[part + 1] - std::min(edges[part + 1], length));
    const uint32_t room = edges[part + 1] - edges[part] - std::min(length, edges[part + 1] - edges[part]);
    const uint32_t planned = std::min(
      highest,
      std::max(lowest, edges[part] + (uint32_t)((uint64_t)room * grain / (partGrains - 1))));
    const uint32_t reach =
      std::min(getSearchRange(grains.hop + grains.overlap), length / 2) / 2;
    firstStart = std::max(lowest, planned - std::min(planned, reach));
    offsets = std::min(highest, planned + reach) - firstStart + 1;
    placed[count] = { begin, planned, partOverlap };

    const GrainReader::Grain& before = placed[count - 1];
    const uint32_t previous = before.start + (begin - before.begin) - partOverlap;
    if (offsets < 2 || partOverlap < 2 * kCoarseStep ||
        !loadPattern(
          pattern, partOverlap, 1, [&](uint32_t i) { return inputAt(previous + i); }))
    {
        return false;
    }
    const int32_t next = (int32_t)firstStart - (int32_t)partOverlap;
    for (uint32_t i = 0; i < offsets + partOverlap; i++)
    {
        sound[i] = inputAt(next + (int32_t)i);
    }

    const uint32_t coarseLength = getCoarseLength(partOverlap);
    if (loadPattern(coarsePattern,
                    coarseLength,
                    kCoarseStep,
                    [&](uint32_t i) { return smoothInputAt(previous + i); }))
    {
        for (uint32_t i = 0; i < getCoarseLength(offsets) + coarseLength; i++)
        {
            coarseSound[i] = smoothInputAt(next + (int32_t)(i * kCoarseStep));
        }
        startSearch(Step::kCoarse, 0, getCoarseLength(offsets));
    }
    else
    {
        startSearch(Step::kFine, 0, offsets);
    }
    return true;
}

void GrainSearch::startSearch(Step step, uint32_t from, uint32_t to)
{
    this->step = step;
    offset = from;
    lastOffset = to;
    bestOffset = from;
    bestMatch = -INFINITY;

    const bool isCoarse = step == Step::kCoarse;
    const uint32_t length = isCoarse ? getCoarseLength(partOverlap) : partOverlap;
    const int16_t* s = (isCoarse ? coarseSound : sound) + from;
    energy = 0;
    for (uint32_t i = 0; i < length; i++)
    {
        energy += s[i] * s[i];
    }
}

// Compares at the current offset and moves on to the next one
void GrainSearch::compare(const int16_t* pattern, uint32_t length, const int16_t* sound)
{
    const int16_t* p = pattern;
    const int16_t* s = sound + offset;
    int64_t sum = 0;
    uint32_t left = length;
    for (; left >= 4; left -= 4, p += 4, s += 4)
    {
        sum += p[0] * s[0];
        sum += p[1] * s[1];
        sum += p[2] * s[2];
        sum += p[3] * s[3];
    }
    for (; left > 0; left--)
    {
        sum += *p++ * *s++;
    }
    // divided by the energy, so that loud places are not preferred
    const float value = (float)sum;
    const float match = value * (value < 0.0f ? -value : value) / ((float)energy + 1.0f);
    if (match > bestMatch)
    {
        bestMatch = match;
        bestOffset = offset;
    }
    if (offset + 1 < lastOffset)
    {
        energy += sound[offset + length] * sound[offset + length] - sound[offset] * sound[offset];
    }
    offset++;
}

uint32_t GrainSearch::process()
{
    uint32_t ready = 0;
    uint32_t work = 0;
    while (work < kWorkPerCall && !isFinished())
    {
        if (step == Step::kLoad)
        {
            work += partOverlap * 16 + 64;
            if (load())
            {
                continue;
            }
        }
        else
        {
            const bool isCoarse = step == Step::kCoarse;
            const uint32_t length = isCoarse ? getCoarseLength(partOverlap) : partOverlap;
            for (; offset < lastOffset && work < kWorkPerCall; work += length)
            {
                compare(isCoarse ? coarsePattern : pattern, length, isCoarse ? coarseSound : sound);
            }
            if (offset < lastOffset)
            {
                break;
            }
            if (isCoarse)
            {
                const uint32_t center = bestOffset * kCoarseStep;
                startSearch(Step::kFine,
                            center > kCoarseStep ? center - kCoarseStep : 0,
                            std::min(offsets, center + kCoarseStep + 1));
                continue;
            }
            placed[count].start = firstStart + bestOffset;
        }

        // this grain is ready
        count++;
        grain++;
        step = Step::kLoad;
        const uint32_t next =
          partBegin + (uint64_t)(partEnd - partBegin) * grain / partGrains;
        ready += next - begin;
        if (grain >= partGrains)
        {
            part++;
            if (!isFinished())
            {
                startPart();
            }
        }
    }
    return ready;
}
