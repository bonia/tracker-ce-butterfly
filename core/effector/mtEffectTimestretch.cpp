#include "mtEffectTimestretch.h"
#include "AudioStream.h"
#include "Platform.h"
#include "TrackerImpl.h"
#include "core/interfacePopups.h"
#include "mtSampleEditorEngine.h"
#include "ptfx_loader.h"
#include "mtStructs.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdint.h>

#define MIN_GRANULES 4
#define UPDATE_BLOCK_LENGTH 8192u

// Heap that has to stay free for the rest of the firmware while a method uses internal RAM
constexpr uint32_t kHeapReserve = 12 * 1024;

// Complex works for this long before the display is updated again
constexpr uint32_t kComplexCallMs = 40;

static uint32_t getMillis()
{
    return TrackerImpl::getInstance()->getPlatform()->getTimer()->millis();
}

// Temporary, to compare the speed on the device: shows the time and the internal RAM of Complex
static uint32_t measuredStart;
static uint32_t measuredMemory;
static void showMeasuredTime()
{
    static char timeText[24];
    static char memoryText[24];
    const uint32_t tenths = (getMillis() - measuredStart + 50) / 100;
    snprintf(timeText, sizeof(timeText), "%u.%u s", (unsigned)(tenths / 10), (unsigned)(tenths % 10));
    snprintf(memoryText, sizeof(memoryText), "RAM %u KB", (unsigned)(measuredMemory / 1024));
    mtPopups.show(0, timeText, memoryText, 6);
}

// Internal RAM used by Complex and Smooth, only allocated while they work
static void* fastMemory = nullptr;

static void releaseFastMemory()
{
    free(fastMemory);
    fastMemory = nullptr;
}

// Returns nullptr if there is not enough
static void* allocateFastMemory(uint32_t size)
{
    releaseFastMemory();
    fastMemory = malloc(size);
    void* reserve = malloc(kHeapReserve);
    if (reserve == nullptr)
    {
        releaseFastMemory();
    }
    free(reserve);
    return fastMemory;
}

mtEffectTimestretchBeat sampleEditorTimestretchBeat;
mtEffectTimestretchNote sampleEditorTimestretchNote;

void mtEffectTimestretchBeat::setParameter(float& value, int idx)
{
    switch (idx)
    {
        case TEMPO:
            value = value == 0.0f ? mtProject.values.globalTempo : value;
            tempo = value;
            break;
        case STEPS: steps = (int)value; break;
        case METHOD:
            switch ((int)(value + 0.5f))
            {
                case timestretchBeatParams::kMethodRepitch: method = Method::kRepitch; break;
                case timestretchBeatParams::kMethodAmiga: method = Method::kAmiga; break;
                case timestretchBeatParams::kMethodSmooth: method = Method::kSmooth; break;
                case timestretchBeatParams::kMethodComplex: method = Method::kComplex; break;
                default: method = Method::kGrain; break;
            }
            break;
        // METHOD is always set before these two
        case PITCH:
            if (method == Method::kAmiga)
            {
                amigaRate = timestretchBeatParams::getAmigaRate((uint8_t)lroundf(value));
            }
            else
            {
                pitch = (int8_t)lroundf(value);
            }
            break;
        case GRAIN:
            if (method == Method::kAmiga)
            {
                amigaGrainSize = value * AUDIO_SAMPLE_RATE_EXACT / 1000;
            }
            else
            {
                granuleDiv = value * 4.0f;
            }
            break;
        default: assert(false); break;
    }
}

void mtEffectTimestretchNote::setParameter(float& value, int idx)
{
    switch (idx)
    {
        case LENGTH:
            value = value == 0.0f ? (float)confirmed[0].selection.length / AUDIO_SAMPLE_RATE_EXACT
                                  : value;
            targetLength = value;
            break;
        case GRANULE_SIZE: granuleSize = (int)value; break;
        default: assert(false);
    }
}

bool mtEffectTimestretchBeat::startProcess()
{
    sequenceSize = (granuleDiv * confirmed[0].selection.length / 4) / (float)steps;

    return mtEffectTimestretch::startProcess();
}

bool mtEffectTimestretchNote::startProcess()
{
    sequenceSize = granuleSize * AUDIO_SAMPLE_RATE_EXACT / 1000;

    return mtEffectTimestretch::startProcess();
}

uint32_t mtEffectTimestretchNote::getExpectedProcessLength()
{
    return AUDIO_SAMPLE_RATE_EXACT * targetLength;
}

uint32_t mtEffectTimestretchBeat::getExpectedProcessLength()
{
    return AUDIO_SAMPLE_RATE_EXACT * (float)steps * 60 / (tempo * 4);
}

bool mtEffectTimestretch::startProcess()
{
    targetSamples = getExpectedProcessLength();

    if (targetSamples > EDIT_BUFF_SIZE / 2)
    {
        mtPopups.show(0, "Stretched sample is too long!");

        finished = true;
        return false;
    }

    if (targetSamples < sequenceSize * MIN_GRANULES)
    {
        sequenceSize = targetSamples / MIN_GRANULES;
    }

    length = confirmed[0].selection.length;

    for (int channel = 0; channel < kChannels; channel++)
    {
        channelParams[channel].srcAddr = confirmed[channel].selection.addr;
        channelParams[channel].dstAddr = processed[channel].selection.addr;
    }

    finished = false;
    measuredStart = getMillis();
    measuredMemory = 0;
    if (method == Method::kComplex)
    {
        startComplex();
        return true;
    }
    if (usesGrains())
    {
        startGrains();
        return true;
    }
    for (int channel = 0; channel < kChannels; channel++)
    {
        ChannelParams& params = channelParams[channel];
        switch (method)
        {
            case Method::kSola:
                params.sola.init(
                  params.dstAddr, params.srcAddr, length, targetSamples, sequenceSize);
                break;
            case Method::kAmiga:
                params.amiga.init(params.dstAddr,
                                  params.srcAddr,
                                  length,
                                  targetSamples,
                                  amigaRate,
                                  amigaGrainSize);
                break;
            case Method::kRepitch:
                params.repitch.init(params.dstAddr, params.srcAddr, length, targetSamples);
                break;
            default: break;
        }
    }

    return true;
}

bool mtEffectTimestretch::usesGrains() const
{
    return method == Method::kGrain || method == Method::kSmooth;
}

void mtEffectTimestretch::startGrains()
{
    // the pitch is changed by playing a longer or shorter result at another speed
    const float speed = pitch == 0 ? 1.0f : powf(2.0f, pitch / 12.0f);
    grainSamples =
      pitch == 0 ? targetSamples : std::max<uint32_t>(1, (uint32_t)(targetSamples * speed + 0.5f));
    uint32_t grainSize = pitch == 0 ? sequenceSize : (uint32_t)(sequenceSize * speed + 0.5f);
    const bool isPlaced = method != Method::kGrain && length >= GrainSearch::kMinInput;
    if (isPlaced)
    {
        grainSize = std::max<uint32_t>(grainSize, GrainSearch::kMinGrain);
    }
    for (int channel = 0; channel < kChannels; channel++)
    {
        channelParams[channel].grains.init(
          channelParams[channel].srcAddr, length, grainSamples, grainSize);
    }
    if (!isPlaced)
    {
        startGrainReading();
        return;
    }

    // Hits are found in the same way and with the same memory as in Complex
    uint8_t* memory = (uint8_t*)PtfxLoader::getScratchBuffer();
    const uint32_t slowSize = ComplexStretch::getSlowMemorySize(length);
    const uint32_t fastSize = ComplexStretch::getFastMemorySize();
    void* fast = allocateFastMemory(fastSize);
    ComplexStretch::Config config;
    for (int channel = 0; channel < kChannels; channel++)
    {
        config.input[channel] = channelParams[channel].srcAddr;
        config.output[channel] = nullptr;
    }
    config.channels = kChannels;
    config.inSamples = length;
    config.outSamples = targetSamples;
    config.pitch = 1.0f;
    config.looped = false;
    config.onlyHits = true;
    complex.init(config, fast != nullptr ? fast : memory + slowSize, fastSize, memory);
    analysedSamples = 0;
    grainStage = GrainStage::kFindHits;
}

void mtEffectTimestretch::startPlacing()
{
    releaseFastMemory();

    // the external memory holds the hits, then the grains, then the work memory if it has to
    const GrainReader& grains = channelParams[kLeft].grains;
    const uint32_t hitsSize = ComplexStretch::getSlowMemorySize(length);
    const uint32_t grainsSize =
      GrainSearch::getMaxGrains(grains, complex.getEdgeCount()) * sizeof(GrainReader::Grain);
    const uint32_t workSize = GrainSearch::getWorkSize(grains);
    uint8_t* memory = (uint8_t*)PtfxLoader::getScratchBuffer() + hitsSize;
    void* work = allocateFastMemory(workSize);
    const uint32_t used = hitsSize + grainsSize + (work == nullptr ? workSize : 0);
    if (used > PtfxLoader::getMaxScratchSize())
    {
        // only possible with extremely long grains
        releaseFastMemory();
        startGrainReading();
        return;
    }
    placedGrains = (GrainReader::Grain*)memory;
    search.init(grains,
                channelParams[kLeft].srcAddr,
                channelParams[kRight].srcAddr,
                complex.getEdges(),
                complex.getEdgeCount(),
                work != nullptr ? work : memory + grainsSize,
                placedGrains);
    grainStage = GrainStage::kPlace;
}

// Returns progress in samples of the result. Half of it is for the steps before reading
uint32_t mtEffectTimestretch::placeGrains()
{
    if (grainStage == GrainStage::kFindHits)
    {
        complex.process();
        if (complex.isFinished())
        {
            startPlacing();
        }
        const uint32_t analysed =
          std::min(length - analysedSamples, ComplexStretch::kHitSamplesPerCall);
        analysedSamples += analysed;
        return (uint64_t)analysed * targetSamples / length / 4;
    }

    const uint32_t ready = search.process();
    if (search.isFinished())
    {
        releaseFastMemory();
        for (int channel = 0; channel < kChannels; channel++)
        {
            channelParams[channel].grains.setPlaced(placedGrains, search.getCount());
        }
        startGrainReading();
    }
    return (uint64_t)ready * targetSamples / grainSamples / 4;
}

void mtEffectTimestretch::startGrainReading()
{
    grainStage = GrainStage::kRead;
    for (int channel = 0; channel < kChannels; channel++)
    {
        ChannelParams& params = channelParams[channel];
        if (pitch != 0)
        {
            params.repitch.init(params.dstAddr, params.grains, grainSamples, targetSamples);
        }
        else
        {
            params.grain.init(params.dstAddr, params.grains, targetSamples);
        }
    }
}

void mtEffectTimestretch::startComplex()
{
    // mono samples have the same data in both channels
    isComplexMono = memcmp(channelParams[kLeft].srcAddr,
                           channelParams[kRight].srcAddr,
                           length * sizeof(int16_t)) == 0;
    const int channels = isComplexMono ? 1 : kChannels;

    // as much internal RAM as there is
    constexpr uint32_t kSizeStep = 2048;
    const uint32_t smallest = ComplexStretch::getFastMemorySize();
    uint32_t fastSize = ComplexStretch::getBestFastMemorySize(channels);
    void* fast = allocateFastMemory(fastSize);
    while (fast == nullptr && fastSize > smallest)
    {
        fastSize = std::max(smallest, fastSize - kSizeStep);
        fast = allocateFastMemory(fastSize);
    }
    measuredMemory = fast != nullptr ? fastSize : 0;

    // Plugins are loaded again when selected, so their memory is free here. When there is not enough
    // internal RAM this holds all of the work memory, which is slower
    uint8_t* slowMemory = (uint8_t*)PtfxLoader::getScratchBuffer();
    if (fast == nullptr)
    {
        fast = slowMemory;
        slowMemory += fastSize;
    }
    assert(fastSize + ComplexStretch::getSlowMemorySize(length) <=
           PtfxLoader::getMaxScratchSize());

    ComplexStretch::Config config;
    for (int channel = 0; channel < kChannels; channel++)
    {
        config.input[channel] = channelParams[channel].srcAddr;
        config.output[channel] = channelParams[channel].dstAddr;
    }
    config.channels = channels;
    config.inSamples = length;
    config.outSamples = targetSamples;
    config.pitch = pitch == 0 ? 1.0f : powf(2.0f, pitch / 12.0f);
    // a part of a sample is played once, the whole one is treated as a loop
    config.looped = confirmed[0].selection.length == confirmed[0].area.length;
    complex.init(config, fast, fastSize, slowMemory);
}

void mtEffectTimestretch::finish()
{
    for (int channel = 0; channel < kChannels; channel++)
    {
        processed[channel].selection.length = targetSamples;
        processed[channel].area.length =
          confirmed[channel].area.length +
          (processed[channel].selection.length - confirmed[channel].selection.length);
    }
    finished = true;
    showMeasuredTime();
}

int32_t mtEffectTimestretch::processBlock()
{
    if (finished)
    {
        return -1;
    }

    if (method == Method::kComplex)
    {
        const uint32_t start = getMillis();
        uint32_t made = 0;
        do
        {
            made += complex.process();
        } while (!complex.isFinished() && getMillis() - start < kComplexCallMs);
        if (complex.isFinished())
        {
            if (isComplexMono)
            {
                memcpy(channelParams[kRight].dstAddr,
                       channelParams[kLeft].dstAddr,
                       targetSamples * sizeof(int16_t));
            }
            releaseFastMemory();
            finish();
        }
        return made;
    }

    if (usesGrains() && grainStage != GrainStage::kRead)
    {
        return placeGrains();
    }

    uint32_t processedSamples = 0;

    for (int channel = 0; channel < kChannels; channel++)
    {
        ChannelParams& params = channelParams[channel];
        switch (method)
        {
            case Method::kSola: processedSamples = params.sola.processSequence(); break;
            case Method::kGrain:
            case Method::kSmooth:
                processedSamples = pitch != 0 ? params.repitch.process(UPDATE_BLOCK_LENGTH)
                                              : params.grain.process(UPDATE_BLOCK_LENGTH);
                break;
            case Method::kAmiga:
                processedSamples = params.amiga.process(UPDATE_BLOCK_LENGTH);
                break;
            case Method::kRepitch:
                processedSamples = params.repitch.process(UPDATE_BLOCK_LENGTH);
                break;
            case Method::kComplex: break;
        }
    }

    if (processedSamples == 0)
    {
        finish();
    }

    if (method == Method::kSmooth)
    {
        return processedSamples / 2;
    }
    return processedSamples;
}

bool mtEffectTimestretch::getProcessState()
{
    return !finished;
}

// Overlap 'inputPrev' with 'inputNew' by sliding the amplitudes during
// overlapSize samples.
void SOLA::processOverlap(int16_t* output,
                          const int16_t* inputPrev,
                          const int16_t* inputNew,
                          uint32_t outSamples)
{
    for (uint32_t i = 0; i < outSamples; i++)
    {
        output[i] =
          (inputPrev[i] * ((int32_t)overlapSize - (int32_t)i) + inputNew[i] * (int32_t)i) /
          (int32_t)overlapSize;
    }
}

void SOLA::init(int16_t* output,
                const int16_t* input,
                uint32_t inSamples,
                uint32_t outSamples,
                uint32_t sequenceSize)
{
    this->output = output;
    this->input = input;
    this->inSamples = inSamples;
    this->outSamples = outSamples;
    this->sequenceSize = sequenceSize;
    overlapSize = sequenceSize / 5;
    seekWindow = sequenceSize / 6;
    seqOffset = input;
    sequenceSkip = (uint64_t)(sequenceSize - overlapSize) * inSamples / outSamples;
    flatSize = (sequenceSize - 2 * (overlapSize));
}

uint32_t SOLA::processSequence()
{
    if (outSamples == 0)
    {
        return 0;
    }

    bool doesSeqOffsetFitMemory =
      inSamples - (((int)(seqOffset - input) + flatSize)) > (sequenceSkip + seekWindow);
    bool doesInputFitMemory = inSamples > (sequenceSkip + seekWindow);

    if (doesSeqOffsetFitMemory && doesInputFitMemory)
    {
        const int16_t* prevOffset;
        const uint32_t flatSizeCapped = std::min(flatSize, outSamples);
        // copy flat mid-sequenceSize from current processing sequenceSize to output
        memcpy(output, seqOffset, flatSizeCapped * sizeof(int16_t));
        // calculate a pointer to overlapSize at end of the processing sequenceSize
        prevOffset = seqOffset + flatSize;

        // update input pointer to theoretical next processing sequenceSize begin
        input += sequenceSkip - overlapSize;
        // granules are joined at the theoretical position. The original code ran a costly
        // cross-correlation search here, but its result was always reduced to offset 0.
        seqOffset = input;

        // do overlapping between previous & new sequenceSize, copy result to output
        processOverlap(output + flatSizeCapped,
                       prevOffset,
                       seqOffset,
                       std::min(overlapSize, outSamples - flatSizeCapped));

        // Update input & sequenceSize pointers by overlapping amount
        seqOffset += overlapSize;
        input += overlapSize;

        // Update output pointer & sample counters
        const uint32_t processed = std::min(sequenceSize - overlapSize, outSamples);
        output += processed;
        inSamples -= sequenceSkip;
        outSamples -= processed;

        return processed;
    }
    else
    {
        // copy leftover in input buffer
        uint32_t offset = seqOffset - input;

        int samplesLeft = std::min(inSamples - offset, outSamples);
        memcpy(output, seqOffset, samplesLeft * sizeof(int16_t));
        output += samplesLeft;
        outSamples -= samplesLeft;

        // zero-out leftover space in out buffer
        if (outSamples > 0)
        {
            memset(output, 0, outSamples * sizeof(int16_t));
        }
        outSamples = 0;

        return samplesLeft;
    }
}
