#include "complexStretch.h"
#include "stretchMethods.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace
{
using Complex = ComplexStretch::Complex;

constexpr uint32_t kWindow = 4096;
constexpr uint32_t kHop = kWindow / 4;
constexpr uint32_t kHalf = kWindow / 2;
constexpr uint32_t kQuarter = kWindow / 4;
constexpr uint32_t kKeep = 240;   // start of a hit copied without changes
constexpr uint32_t kFadeOut = 96; // at the end of a part, over the start of the next one
constexpr uint32_t kFadeIn = 24;

constexpr uint32_t kHitWindow = 1024;
constexpr uint32_t kHitHop = 240;
constexpr uint32_t kHitGap = 2400;
constexpr float kHitLevel = 0.25f; // compared to the strongest hit
constexpr uint32_t kHitEdge = kWindow / 4;
constexpr uint32_t kHitFramesPerCall = ComplexStretch::kHitSamplesPerCall / kHitHop;
constexpr uint32_t kLoopExtension = 4320; // kWindow rounded up to a multiple of kHitHop
// the loop point is a hit when one is found this close. Hits are found a bit too early
constexpr uint32_t kSeamBefore = 700;
constexpr uint32_t kSeamAfter = 240;

constexpr uint32_t kMaxReach = 32;
constexpr uint32_t kResampleHistory = 2 * kMaxReach + 8;
constexpr uint32_t kResampleWindow = RepitchKernel::kWindowSize / 2;
constexpr uint32_t kHeld = kFadeOut + kResampleHistory;
constexpr uint32_t kMinLoop = 1024;

constexpr uint32_t kAhead = 220;                   // limiter, 5 ms
constexpr float kRelease = 1.0f / (44100 * 0.05f); // 50 ms
constexpr float kCeiling = 0.99f * 32768.0f;
constexpr uint32_t kUnity = 1u << 24;
constexpr uint32_t kSeamRamp = 2048;

inline Complex operator+(Complex a, Complex b)
{
    return { a.re + b.re, a.im + b.im };
}
inline Complex operator-(Complex a, Complex b)
{
    return { a.re - b.re, a.im - b.im };
}
inline Complex operator*(Complex a, Complex b)
{
    return { a.re * b.re - a.im * b.im, a.re * b.im + a.im * b.re };
}
inline Complex conj(Complex a)
{
    return { a.re, -a.im };
}
inline float power(Complex a)
{
    return a.re * a.re + a.im * a.im;
}
inline float root(float x)
{
#if defined(__arm__)
    // the firmware is built with -fno-builtin, sqrtf would be a slow library call
    float result;
    __asm__("vsqrt.f32 %0, %1" : "=t"(result) : "t"(x));
    return result;
#else
    return sqrtf(x);
#endif
}
inline Complex unit(Complex a)
{
    const float size = root(power(a));
    if (size < 1e-10f)
    {
        return { 1.0f, 0.0f };
    }
    const float scale = 1.0f / size;
    return { a.re * scale, a.im * scale };
}
inline int16_t toSample(float x)
{
    const int32_t value = (int32_t)(x < 0.0f ? x - 0.5f : x + 0.5f);
    return std::max<int32_t>(INT16_MIN, std::min<int32_t>(INT16_MAX, value));
}

// natural logarithm for x >= 1
inline float logarithm(float x)
{
    uint32_t bits;
    memcpy(&bits, &x, sizeof(bits));
    int32_t exponent = (int32_t)(bits >> 23) - 127;
    bits = (bits & 0x7fffff) | 0x3f800000;
    float mantissa;
    memcpy(&mantissa, &bits, sizeof(mantissa));
    if (mantissa > 1.41421356f)
    {
        mantissa *= 0.5f;
        exponent++;
    }
    const float t = (mantissa - 1.0f) / (mantissa + 1.0f);
    const float t2 = t * t;
    return exponent * 0.69314718f + t * (2.0f + t2 * (0.66666667f + t2 * 0.4f));
}

// turns holds exp(-2 pi i k / kWindow) for the first quarter
inline float hann(const Complex* turns, uint32_t i)
{
    if (i > kHalf)
    {
        i = kWindow - i;
    }
    return 0.5f - 0.5f * (i <= kQuarter ? turns[i].re : -turns[kHalf - i].re);
}

// Multiplies kWindow values with hann()
void applyWindow(float* data, const Complex* turns)
{
    for (uint32_t i = 0; i < kQuarter; i++)
    {
        const float rising = 0.5f * turns[i].re;
        const float falling = 0.5f * turns[kQuarter - i].re;
        data[i] *= 0.5f - rising;
        data[kQuarter + i] *= 0.5f + falling;
        data[2 * kQuarter + i] *= 0.5f + rising;
        data[3 * kQuarter + i] *= 0.5f - falling;
    }
}

// The external memory is much faster when many samples are read at once
constexpr uint32_t kCopied = 128;

// size is a power of 2, up to kHalf
void fft(Complex* data, uint32_t size, const Complex* turns)
{
    for (uint32_t i = 1, j = 0; i < size; i++)
    {
        uint32_t bit = size >> 1;
        for (; j & bit; bit >>= 1)
        {
            j ^= bit;
        }
        j ^= bit;
        if (i < j)
        {
            std::swap(data[i], data[j]);
        }
    }

    uint32_t quarter = 1;
    if (__builtin_ctz(size) & 1)
    {
        for (uint32_t i = 0; i < size; i += 2)
        {
            const Complex a = data[i];
            const Complex b = data[i + 1];
            data[i] = a + b;
            data[i + 1] = a - b;
        }
        quarter = 2;
    }

    // two radix 2 stages at once
    for (; quarter < size; quarter *= 4)
    {
        const uint32_t stride = kWindow / (4 * quarter);
        for (uint32_t k = 0; k < quarter; k++)
        {
            const Complex w1 = turns[k * stride];
            const Complex w2 = { w1.re * w1.re - w1.im * w1.im, 2.0f * w1.re * w1.im };
            const Complex w3 = w1 * w2;
            for (Complex* p = data + k; p < data + size; p += 4 * quarter)
            {
                const Complex a = p[0];
                const Complex b = p[quarter] * w2;
                const Complex c = p[2 * quarter] * w1;
                const Complex d = p[3 * quarter] * w3;
                const Complex even = a + b;
                const Complex odd = a - b;
                const Complex sum = c + d;
                const Complex difference = c - d;
                p[0] = even + sum;
                p[2 * quarter] = even - sum;
                p[quarter] = { odd.re + difference.im, odd.im - difference.re };
                p[3 * quarter] = { odd.re - difference.im, odd.im + difference.re };
            }
        }
    }
}

// Transform of kWindow real values stored as kHalf pairs. The first and the last frequency have no
// imaginary part, they are both kept in the first element.
void realForward(Complex* data, const Complex* turns)
{
    fft(data, kHalf, turns);
    const Complex zero = data[0];
    data[0] = { zero.re + zero.im, zero.re - zero.im };
    for (uint32_t k = 1; k < kQuarter; k++)
    {
        const Complex a = data[k];
        const Complex b = conj(data[kHalf - k]);
        const Complex even = { 0.5f * (a.re + b.re), 0.5f * (a.im + b.im) };
        const Complex odd = { 0.5f * (a.im - b.im), 0.5f * (b.re - a.re) };
        const Complex turned = odd * turns[k];
        data[k] = even + turned;
        data[kHalf - k] = conj(even - turned);
    }
    data[kQuarter] = conj(data[kQuarter]);
}

// The result is scaled by kHalf, and every second value has the opposite sign
void realInverse(Complex* data, const Complex* turns)
{
    const Complex zero = data[0];
    data[0] = { 0.5f * (zero.re + zero.im), -0.5f * (zero.re - zero.im) };
    for (uint32_t k = 1; k < kQuarter; k++)
    {
        const Complex a = data[k];
        const Complex b = conj(data[kHalf - k]);
        const Complex even = { 0.5f * (a.re + b.re), 0.5f * (a.im + b.im) };
        const Complex difference = { 0.5f * (a.re - b.re), 0.5f * (a.im - b.im) };
        const Complex odd = difference * conj(turns[k]);
        // conjugated, so that the forward transform can be used
        data[k] = { even.re - odd.im, -even.im - odd.re };
        data[kHalf - k] = { even.re + odd.im, even.im - odd.re };
    }
    // data[kQuarter] would be conjugated twice
    fft(data, kHalf, turns);
}
}

struct ComplexStretch::Fast
{
    Complex work[kHalf];
    Complex turns[kQuarter + 1];
};

struct ComplexStretch::Slow
{
    Complex spectrum[2][kMaxChannels][kHalf]; // before turning, of the last two windows
    // the turn of each peak is used up to the middle between it and the next one
    uint32_t peakCount[2];
    uint16_t peaks[2][kHalf / 2];
    Complex peakTurns[2][kHalf / 2];

    float power[kHalf + 1];
    float sum[kMaxChannels][kWindow];

    float carry[kMaxChannels][kFadeOut];
    float nextCarry[kMaxChannels][kFadeOut];
    float held[kMaxChannels][kHeld];
    int16_t history[kMaxChannels][kResampleHistory];

    float delayed[kAhead][kMaxChannels];
    uint32_t peakPosition[kAhead];
    uint32_t peakGain[kAhead];
    uint32_t recent[kAhead];
};

namespace
{
uint32_t getRisesCount(uint32_t inSamples)
{
    return (inSamples + 2 * kLoopExtension) / kHitHop + 1;
}
}

uint32_t ComplexStretch::getFastMemorySize()
{
    return sizeof(Fast);
}

uint32_t ComplexStretch::getBestFastMemorySize(int channels)
{
    return sizeof(Fast) + sizeof(Slow::power) + sizeof(Slow::delayed) +
           channels * sizeof(Slow::sum[0]);
}

uint32_t ComplexStretch::getSlowMemorySize(uint32_t inSamples)
{
    const uint32_t maxEdges = (inSamples + 2 * kLoopExtension) / kHitGap + 3;
    return sizeof(Slow) + getRisesCount(inSamples) * sizeof(float) + maxEdges * sizeof(uint32_t);
}

void ComplexStretch::init(const Config& config,
                          void* fastMemory,
                          uint32_t fastSize,
                          void* slowMemory)
{
    this->config = config;
    fast = (Fast*)fastMemory;
    slow = (Slow*)slowMemory;
    rises = (float*)(slow + 1);
    edges = (uint32_t*)(rises + getRisesCount(config.inSamples));

    // the most used ones for their size come first
    uint8_t* fastFree = (uint8_t*)(fast + 1);
    uint32_t fastLeft = fastSize - sizeof(Fast);
    const auto place = [&](void* slowPlace, uint32_t size) -> void*
    {
        if (size > fastLeft)
        {
            return slowPlace;
        }
        void* result = fastFree;
        fastFree += size;
        fastLeft -= size;
        return result;
    };
    powers = (float*)place(slow->power, sizeof(slow->power));
    lastLevels = powers;
    delayed = (float(*)[kMaxChannels])place(slow->delayed, sizeof(slow->delayed));
    for (int c = 0; c < config.channels; c++)
    {
        sum[c] = (float*)place(slow->sum[c], sizeof(slow->sum[c]));
    }

    if (config.inSamples == 0 || config.outSamples == 0)
    {
        stage = Stage::kFinished;
        return;
    }

    for (uint32_t k = 0; k <= kQuarter; k++)
    {
        const float angle = 2.0f * 3.14159265f * k / kWindow;
        fast->turns[k] = { cosf(angle), -sinf(angle) };
    }
    fast->turns[kQuarter].re = 0.0f;

    ratio = (double)config.outSamples / config.inSamples * config.pitch;
    stretched = std::max<uint32_t>(1, (uint32_t)(config.inSamples * ratio + 0.5));
    resampling = config.pitch != 1.0f;
    if (stretched < kMinLoop || config.inSamples < kMinLoop)
    {
        this->config.looped = false;
    }

    first = 0;
    part = 0;
    const bool findStart = this->config.looped && config.inSamples >= 2 * kLoopExtension;
    startAnalysis(findStart ? kLoopExtension : 0);
    stage = findStart ? Stage::kFindLoopStart : Stage::kFindHits;

    memset(slow->carry, 0, sizeof(slow->carry));
    memset(slow->history, 0, sizeof(slow->history));
    latest = 0;
    streamPosition = 0;
    limiterFed = 0;
    limiterMade = 0;
    limiterFirst = 0;
    limiterCount = 0;
}

uint32_t ComplexStretch::process()
{
    const uint32_t begin = limiterMade;
    switch (stage)
    {
        case Stage::kFindLoopStart:
        case Stage::kFindHits:
            if (frame < frameCount)
            {
                const uint32_t end = std::min(frame + kHitFramesPerCall, frameCount);
                analyseFrames(frame, end);
                frame = end;
            }
            else if (stage == Stage::kFindLoopStart)
            {
                findLoopStart();
                stage = Stage::kFindHits;
            }
            else
            {
                setEdges();
                if (config.onlyHits)
                {
                    stage = Stage::kFinished;
                    break;
                }
                prepareOutput();
                stage = Stage::kNextPart;
            }
            break;
        case Stage::kNextPart:
            if (part + 1 >= edgeCount)
            {
                finishStream();
                stage = Stage::kFinished;
            }
            else if (startPart())
            {
                stage = Stage::kStretchPart;
            }
            else
            {
                part++;
            }
            break;
        case Stage::kStretchPart:
            stretchHop();
            if (hopPosition >= partTotal + kHalf)
            {
                memcpy(slow->carry, slow->nextCarry, sizeof(slow->carry));
                part++;
                stage = Stage::kNextPart;
            }
            break;
        case Stage::kFinished: break;
    }
    return limiterMade - begin;
}

//******************* FINDING HITS

void ComplexStretch::startAnalysis(uint32_t extension)
{
    this->extension = extension;
    analysedLength = config.inSamples + 2 * extension;
    frameCount = analysedLength / kHitHop + 1;
    frame = 0;
    analysedUntil = 0;
}

// Measures how much louder each frequency gets, two frames with one transform. rises[i] is the
// change from frame i to i + 1. Continues from the previous call when begin was its end
void ComplexStretch::analyseFrames(uint32_t begin, uint32_t end)
{
    Complex* work = fast->work;
    const float level = 200.0f / 32768.0f;

    for (uint32_t frame = begin; frame < end; frame += 2)
    {
        for (uint32_t half = 0; half < 2; half++)
        {
            // position in the repeated input, silence outside of it
            int32_t position = (int32_t)((frame + half) * kHitHop) - (int32_t)(kHitWindow / 2);
            uint32_t source =
              ((uint32_t)std::max<int32_t>(position, 0) + first + config.inSamples - extension) %
              config.inSamples;
            float* target = half == 0 ? &work[0].re : &work[0].im;
            for (uint32_t i = 0; i < kHitWindow;)
            {
                if (position < 0 || position >= (int32_t)analysedLength)
                {
                    target[2 * i++] = 0.0f;
                    position++;
                    continue;
                }
                int16_t copied[kMaxChannels][kCopied];
                const uint32_t count = std::min(std::min(kHitWindow - i, kCopied),
                                                std::min(analysedLength - (uint32_t)position,
                                                         config.inSamples - source));
                for (int c = 0; c < config.channels; c++)
                {
                    memcpy(copied[c], config.input[c] + source, count * sizeof(int16_t));
                }
                for (uint32_t j = 0; j < count; j++, i++)
                {
                    float value = copied[0][j];
                    if (config.channels > 1)
                    {
                        value = 0.5f * (value + copied[1][j]);
                    }
                    target[2 * i] = value * hann(fast->turns, i * (kWindow / kHitWindow));
                }
                position += count;
                source += count;
                if (source == config.inSamples)
                {
                    source = 0;
                }
            }
        }
        fft(work, kHitWindow, fast->turns);

        float riseA = 0.0f;
        float riseB = 0.0f;
        for (uint32_t k = 0; k <= kHitWindow / 2; k++)
        {
            const Complex a = work[k];
            const Complex b = conj(work[(kHitWindow - k) % kHitWindow]);
            const float levelA = logarithm(1.0f + level * 0.5f * root(power(a + b)));
            const float levelB = logarithm(1.0f + level * 0.5f * root(power(a - b)));
            riseA += std::max(0.0f, levelA - lastLevels[k]);
            riseB += std::max(0.0f, levelB - levelA);
            lastLevels[k] = levelB;
        }
        if (frame > 0 && (frame > begin || begin == analysedUntil))
        {
            rises[frame - 1] = riseA;
        }
        if (frame + 1 < frameCount)
        {
            rises[frame] = riseB;
        }
    }
    analysedUntil = end;
}

// Writes positions in the analysed input to found, returns their number
uint32_t ComplexStretch::pickHits(uint32_t* found)
{
    const uint32_t count = frameCount - 1;
    uint32_t foundCount = 0;
    float highest = 0.0f;
    for (uint32_t i = 0; i < count; i++)
    {
        highest = std::max(highest, rises[i]);
    }

    bool hasPrevious = false;
    uint32_t previous = 0;
    for (uint32_t i = 3; i + 3 < count; i++)
    {
        const float here = rises[i];
        if (here <= highest * kHitLevel || (hasPrevious && i * kHitHop <= previous + kHitGap) ||
            *std::max_element(rises + i - 3, rises + i + 4) > here)
        {
            continue;
        }
        previous = (i + 1) * kHitHop - kHitWindow / 4;
        hasPrevious = true;
        if (previous > kHitEdge && previous + kHitEdge < analysedLength)
        {
            found[foundCount++] = previous;
        }
    }
    return foundCount;
}

// When a sound goes on over the loop point, the first hit is used as the beginning
void ComplexStretch::findLoopStart()
{
    const uint32_t length = config.inSamples;
    const uint32_t foundCount = pickHits(edges);
    bool isSeamHit = false;
    uint32_t firstHit = length;
    for (uint32_t i = 0; i < foundCount; i++)
    {
        if (edges[i] < extension || edges[i] - extension >= length)
        {
            continue;
        }
        const uint32_t position = edges[i] - extension;
        firstHit = std::min(firstHit, position);
        isSeamHit |= position <= kSeamAfter || position + kSeamBefore >= length;
    }
    first = isSeamHit || firstHit == length ? 0 : firstHit;

    startAnalysis(0);
    if (first == 0)
    {
        // Same frames as before, only the ones that reach over the ends are different
        memmove(rises, rises + kLoopExtension / kHitHop, (frameCount - 1) * sizeof(float));
        analyseFrames(0, 4);
        analyseFrames(frameCount - 6, frameCount);
        frame = frameCount;
    }
}

void ComplexStretch::setEdges()
{
    edges[0] = 0;
    edgeCount = 1 + pickHits(edges + 1);
    edges[edgeCount++] = config.inSamples;
}

void ComplexStretch::prepareOutput()
{
    // when looped, the first samples are written last
    const uint32_t rotation =
      config.looped ? (uint32_t)(first * ratio + 0.5) % stretched : 0;
    outputStart = config.looped ? rotation + kFadeOut : 0;
    if (resampling)
    {
        const double speed =
          config.looped ? (double)stretched / config.outSamples : (double)config.pitch;
        resampleReach = RepitchKernel::build((float)speed);
        resampleStep = (uint64_t)(speed * 4294967296.0);
        resampleFed = config.looped ? kFadeOut : 0;
        resampleMade = 0;
        double center = 0.0;
        outputStart = 0;
        if (config.looped)
        {
            outputStart = (uint32_t)((rotation + kFadeOut + resampleReach + 1) / speed) + 1;
            center = outputStart * speed - rotation;
        }
        resampleCenter = (uint64_t)(center * 4294967296.0);
    }
    outputStart %= config.outSamples;
}

//******************* STRETCHING

uint32_t ComplexStretch::toStretched(uint32_t inputPosition) const
{
    return (uint32_t)(inputPosition * ratio + 0.5);
}

bool ComplexStretch::startPart()
{
    const uint32_t from = toStretched(edges[part]);
    const uint32_t to = toStretched(edges[part + 1]);
    if (from == to)
    {
        return false;
    }
    partFrom = edges[part];
    partLength = edges[part + 1] - edges[part];
    partFrames = to - from;
    partTotal = partFrames + kFadeOut;
    partKeep = std::min(kKeep, std::min(partLength / 2, partFrames / 2));
    partFadesIn = from != 0 || config.looped;
    hopPosition = 0;
    for (int c = 0; c < config.channels; c++)
    {
        memset(sum[c], 0, kWindow * sizeof(float));
    }
    memset(slow->nextCarry, 0, sizeof(slow->nextCarry));
    return true;
}

// Loads kWindow samples into the work memory. The part begins after kWindow silent samples, and
// its end is mirrored so that the next hit is not mixed in
void ComplexStretch::loadWindow(uint32_t start, int channel)
{
    const int16_t* input = config.input[channel];
    float* work = (float*)fast->work;
    const uint32_t mirrored = std::min(kWindow, partLength - 1);

    for (uint32_t i = 0; i < kWindow;)
    {
        uint32_t count = kWindow - i;
        if (start + i < kWindow)
        {
            count = std::min(count, kWindow - (start + i));
            memset(work + i, 0, count * sizeof(float));
            i += count;
            continue;
        }

        const uint32_t position = start + i - kWindow;
        if (position >= partLength + mirrored)
        {
            memset(work + i, 0, count * sizeof(float));
            break;
        }

        const bool isMirrored = position >= partLength;
        uint32_t source =
          first + partFrom + (isMirrored ? 2 * partLength - 2 - position : position);
        if (source >= config.inSamples)
        {
            source -= config.inSamples;
        }
        int16_t copied[kCopied];
        count = std::min(count, kCopied);
        if (isMirrored)
        {
            count = std::min(count, std::min(partLength + mirrored - position, source + 1));
            memcpy(copied, input + source + 1 - count, count * sizeof(int16_t));
            for (uint32_t j = count; j-- > 0; i++)
            {
                work[i] = copied[j];
            }
        }
        else
        {
            count = std::min(count, std::min(partLength - position, config.inSamples - source));
            memcpy(copied, input + source, count * sizeof(int16_t));
            for (uint32_t j = 0; j < count; j++, i++)
            {
                work[i] = copied[j];
            }
        }
    }
    applyWindow(work, fast->turns);
}

// Finds the peaks in the sum of the power of all channels
void ComplexStretch::findPeaks()
{
    uint16_t* peaks = slow->peaks[latest];
    uint32_t count = 0;
    for (uint32_t k = 2; k + 2 <= kHalf; k++)
    {
        const float here = powers[k];
        if (here > 0.0f && here >= powers[k + 1] && here >= powers[k - 1] &&
            here >= powers[k + 2] && here >= powers[k - 2] && count < kHalf / 2)
        {
            peaks[count++] = k;
        }
    }
    slow->peakCount[latest] = count;
}

// Finds turns for the latest spectrum so that it continues the previous result. One turn is used
// around each peak, and for all channels, to keep the shape of the sound and the stereo image
void ComplexStretch::continuePhases(uint32_t earlier)
{
    const uint32_t count = slow->peakCount[latest];
    const uint16_t* peaks = slow->peaks[latest];
    Complex* turns = slow->peakTurns[latest];
    const uint32_t before = latest ^ 1;
    const uint32_t countBefore = slow->peakCount[before];
    const uint16_t* peaksBefore = slow->peaks[before];
    const Complex(*now)[kHalf] = slow->spectrum[latest];

    for (int c = 0; c < config.channels; c++)
    {
        loadWindow(earlier, c);
        realForward(fast->work, fast->turns);
        uint32_t near = 0; // peak before that was used at this frequency
        for (uint32_t i = 0; i < count; i++)
        {
            const uint32_t k = peaks[i];
            const int loudest =
              config.channels > 1 && power(now[1][k]) > power(now[0][k]) ? 1 : 0;
            if (loudest != c)
            {
                continue;
            }
            Complex made = slow->spectrum[before][c][k];
            if (countBefore > 0)
            {
                while (near + 1 < countBefore &&
                       k > (uint32_t)(peaksBefore[near] + peaksBefore[near + 1]) / 2)
                {
                    near++;
                }
                made = made * slow->peakTurns[before][near];
            }
            turns[i] = unit(unit(made) * conj(unit(fast->work[k])));
        }
    }
}

// Loads the latest spectrum with its turns into the work memory
void ComplexStretch::loadContinued(int channel)
{
    const uint32_t count = slow->peakCount[latest];
    const uint16_t* peaks = slow->peaks[latest];
    const Complex* turns = slow->peakTurns[latest];
    Complex* work = fast->work;

    memcpy(work, slow->spectrum[latest][channel], sizeof(fast->work));
    if (count == 0)
    {
        return;
    }
    work[0].re *= turns[0].re;
    work[0].im *= turns[count - 1].re;
    uint32_t k = 1;
    for (uint32_t i = 0; i < count; i++)
    {
        // up to the middle between two peaks
        const uint32_t end = i + 1 < count ? (peaks[i] + peaks[i + 1]) / 2 + 1 : kHalf;
        const Complex turn = turns[i];
        for (; k < end; k++)
        {
            work[k] = work[k] * turn;
        }
    }
}

// Adds the result of the spectrum in the work memory
void ComplexStretch::overlapAdd(int channel)
{
    realInverse(fast->work, fast->turns);
    float* work = (float*)fast->work;
    for (uint32_t i = 0; i < kWindow; i += 2)
    {
        const float scale = 1.0f / kHalf;
        work[i] *= scale;
        work[i + 1] *= -scale;
    }
    applyWindow(work, fast->turns);

    const uint32_t begin = (hopPosition + kHalf) % kWindow;
    for (uint32_t i = 0; i < kWindow - kHop; i += kHop)
    {
        float* to = sum[channel] + (begin + i) % kWindow;
        for (uint32_t j = 0; j < kHop; j++)
        {
            to[j] += work[i + j];
        }
    }
    // this part was passed on after the previous window
    memcpy(sum[channel] + (begin + kWindow - kHop) % kWindow,
           work + kWindow - kHop,
           kHop * sizeof(float));
}

void ComplexStretch::stretchHop()
{
    const uint32_t t = hopPosition;
    double source = t;
    if (t > partKeep)
    {
        source = partKeep + (double)(t - partKeep) * (partLength - partKeep) /
                              (partFrames - partKeep);
    }
    const uint32_t lastStart = partLength + std::min(kWindow, partLength - 1) + 3 * kWindow;
    const uint32_t start = std::min((uint32_t)(source + 0.5) + kHalf, lastStart);

    latest ^= 1;
    slow->peakCount[latest] = 0;
    const bool isContinued = t > partKeep;
    for (int c = 0; c < config.channels; c++)
    {
        const Complex* work = fast->work;
        loadWindow(start, c);
        realForward(fast->work, fast->turns);
        memcpy(slow->spectrum[latest][c], work, sizeof(fast->work));
        if (!isContinued)
        {
            overlapAdd(c);
            continue;
        }
        for (uint32_t k = 1; k < kHalf; k++)
        {
            powers[k] = (c == 0 ? 0.0f : powers[k]) + power(work[k]);
        }
        powers[0] = (c == 0 ? 0.0f : powers[0]) + work[0].re * work[0].re;
        powers[kHalf] = (c == 0 ? 0.0f : powers[kHalf]) + work[0].im * work[0].im;
    }
    if (isContinued)
    {
        findPeaks();
        continuePhases(start > kHop ? start - kHop : 0);
        for (int c = 0; c < config.channels; c++)
        {
            loadContinued(c);
            overlapAdd(c);
        }
    }
    emitPart();
    hopPosition += kHop;
}

// Passes on the samples that the next windows do not change anymore
void ComplexStretch::emitPart()
{
    if (hopPosition < kHalf)
    {
        // before the beginning of the part
        return;
    }

    const uint32_t begin = hopPosition - kHalf;
    const uint32_t end = std::min(begin + kHop, partTotal);
    float* block[kMaxChannels] = { (float*)fast->work, (float*)fast->work + kHop };

    for (int c = 0; c < config.channels; c++)
    {
        const float* sum = this->sum[c] + begin % kWindow;
        for (uint32_t i = begin; i < end; i++)
        {
            if (i >= kHop && i < partFrames)
            {
                block[c][i - begin] = sum[i - begin] / 1.5f;
                continue;
            }
            // overlapping windows add up to 1.5, but there is none before the beginning
            float weight = 1.5f;
            if (i < kHop)
            {
                const float missing = hann(fast->turns, i + 3 * kHop);
                weight -= missing * missing;
            }
            float value = sum[i - begin] / weight;
            if (i < partKeep)
            {
                value = config.input[c][(first + partFrom + i) % config.inSamples];
            }
            if (i < kFadeIn && partFadesIn)
            {
                value *= (float)i / kFadeIn;
            }
            const uint32_t left = partTotal - 1 - i;
            if (left < kFadeOut)
            {
                value *= (float)left / (kFadeOut - 1);
            }
            if (i < kFadeOut)
            {
                value += slow->carry[c][i];
            }
            if (i < partFrames)
            {
                block[c][i - begin] = value;
            }
            else
            {
                slow->nextCarry[c][i - partFrames] = value;
            }
        }
    }

    if (begin < partFrames)
    {
        pushStretched(block, std::min(end, partFrames) - begin);
    }
}

//******************* OUTPUT

void ComplexStretch::pushStretched(const float* const* block, uint32_t count)
{
    const float* rest[kMaxChannels] = { block[0], block[1] };

    // the end of a loop fades out over its beginning, so that is kept until the end is known
    if (config.looped && streamPosition < kHeld)
    {
        const uint32_t held = std::min(count, kHeld - streamPosition);
        for (int c = 0; c < config.channels; c++)
        {
            memcpy(slow->held[c] + streamPosition, block[c], held * sizeof(float));
        }
        if (streamPosition < kFadeOut)
        {
            const uint32_t skipped = std::min(count, kFadeOut - streamPosition);
            for (int c = 0; c < config.channels; c++)
            {
                rest[c] += skipped;
            }
            streamPosition += skipped;
            count -= skipped;
        }
    }
    streamPosition += count;

    if (resampling)
    {
        resample(rest, count);
        return;
    }
    for (uint32_t i = 0; i < count; i++)
    {
        float frame[kMaxChannels];
        for (int c = 0; c < config.channels; c++)
        {
            frame[c] = rest[c][i];
        }
        limit(frame);
    }
}

void ComplexStretch::resample(const float* const* block, uint32_t count)
{
    uint32_t done = 0;
    while (done < count)
    {
        const uint32_t added = std::min(count - done, kResampleWindow - kResampleHistory);
        for (int c = 0; c < config.channels; c++)
        {
            int16_t* window = RepitchKernel::getWindow() + c * kResampleWindow;
            memcpy(window, slow->history[c], sizeof(slow->history[c]));
            for (uint32_t i = 0; i < added; i++)
            {
                // half level, there is no limiter before this point
                window[kResampleHistory + i] = toSample(0.5f * block[c][done + i]);
            }
        }
        done += added;
        resampleFed += added;

        // position of the first sample in the window, may be negative
        const int32_t origin = (int32_t)(resampleFed - added) - (int32_t)kResampleHistory;
        while (resampleMade < config.outSamples &&
               (uint32_t)(resampleCenter >> 32) + resampleReach < resampleFed)
        {
            const int32_t center = (int32_t)(resampleCenter >> 32) - origin;
            float frame[kMaxChannels];
            for (int c = 0; c < config.channels; c++)
            {
                const int16_t* window = RepitchKernel::getWindow() + c * kResampleWindow;
                frame[c] = 2.0f * RepitchKernel::read(
                                    window + center, (uint32_t)resampleCenter, resampleReach);
            }
            limit(frame);
            resampleCenter += resampleStep;
            resampleMade++;
        }

        for (int c = 0; c < config.channels; c++)
        {
            memcpy(slow->history[c],
                   RepitchKernel::getWindow() + c * kResampleWindow + added,
                   sizeof(slow->history[c]));
        }
    }
}

uint32_t ComplexStretch::outputIndex(uint32_t position) const
{
    const uint32_t untilEnd = config.outSamples - outputStart;
    return position < untilEnd ? outputStart + position : position - untilEnd;
}

// Lowers peaks above full scale smoothly, starting before they come. All channels get the same
// gain. Only gains below 1 are kept in the queue, the lowest one is always first
void ComplexStretch::limit(const float* frame)
{
    if (limiterFed >= config.outSamples)
    {
        return;
    }
    const uint32_t position = limiterFed++;
    float peak = 0.0f;
    for (int c = 0; c < config.channels; c++)
    {
        delayed[position % kAhead][c] = frame[c];
        peak = std::max(peak, frame[c] < 0.0f ? -frame[c] : frame[c]);
    }
    if (peak > kCeiling)
    {
        const uint32_t gain = (uint32_t)(kCeiling / peak * kUnity);
        while (limiterCount > 0 &&
               slow->peakGain[(limiterFirst + limiterCount - 1) % kAhead] >= gain)
        {
            limiterCount--;
        }
        const uint32_t slot = (limiterFirst + limiterCount++) % kAhead;
        slow->peakGain[slot] = gain;
        slow->peakPosition[slot] = position;
    }
    if (position + 1 >= kAhead)
    {
        writeFrame(position + 1 - kAhead);
    }
}

void ComplexStretch::writeFrame(uint32_t position)
{
    if (limiterCount > 0 && slow->peakPosition[limiterFirst] < position)
    {
        limiterFirst = (limiterFirst + 1) % kAhead;
        limiterCount--;
    }
    const uint32_t needed = limiterCount > 0 ? slow->peakGain[limiterFirst] : kUnity;

    if (position == 0)
    {
        limiterHeld = needed;
        limiterSum = needed * kAhead;
        std::fill(slow->recent, slow->recent + kAhead, needed);
    }
    else if (needed < kUnity || limiterHeld < kUnity || limiterSum < kUnity * kAhead)
    {
        const uint32_t released =
          limiterHeld < kUnity ? limiterHeld + (uint32_t)((kUnity - limiterHeld) * kRelease) + 1
                               : kUnity;
        limiterHeld = std::min(needed, released);
        uint32_t& recent = slow->recent[position % kAhead];
        limiterSum += limiterHeld - recent;
        recent = limiterHeld;
    }

    const float gain = limiterSum * (1.0f / ((float)kUnity * kAhead));
    const uint32_t to = outputIndex(position);
    for (int c = 0; c < config.channels; c++)
    {
        config.output[c][to] = toSample(delayed[position % kAhead][c] * gain);
    }
    if (position == 0)
    {
        gainAtStart = gain;
    }
    gainAtEnd = gain;
    limiterMade++;
}

void ComplexStretch::finishStream()
{
    float* block[kMaxChannels] = { (float*)fast->work, (float*)fast->work + kHop };
    if (config.looped)
    {
        for (int c = 0; c < config.channels; c++)
        {
            memcpy(block[c], slow->held[c], sizeof(slow->held[c]));
            for (uint32_t i = 0; i < kFadeOut; i++)
            {
                block[c][i] += slow->carry[c][i];
            }
        }
        pushStretched(block, resampling ? kHeld : kFadeOut);
    }

    // silence after the end
    memset(fast->work, 0, sizeof(fast->work));
    while (resampling && resampleMade < config.outSamples)
    {
        resample(block, kHop);
    }
    while (limiterFed < config.outSamples)
    {
        const float silence[kMaxChannels] = {};
        limit(silence);
    }
    while (limiterMade < config.outSamples)
    {
        writeFrame(limiterMade);
    }
    if (config.looped)
    {
        matchLoopGain();
    }
}

// The limiter starts and ends at the same place of the loop, but not with the same gain
void ComplexStretch::matchLoopGain()
{
    const bool lowerEnd = gainAtStart < gainAtEnd;
    const float target = lowerEnd ? gainAtStart / gainAtEnd : gainAtEnd / gainAtStart;
    const uint32_t count = std::min(kSeamRamp, config.outSamples / 4);
    if (target > 0.9999f)
    {
        return;
    }
    for (uint32_t i = 0; i < count; i++)
    {
        const float gain = target + (1.0f - target) * i / count;
        const uint32_t at = outputIndex(lowerEnd ? config.outSamples - 1 - i : i);
        for (int c = 0; c < config.channels; c++)
        {
            config.output[c][at] = toSample(config.output[c][at] * gain);
        }
    }
}
