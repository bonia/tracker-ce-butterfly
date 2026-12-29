#include "AudioDataUtilities.h"

#include "mtAudioUtil.h"

#include <cstring>

struct ReaderPcm8
{
    static int16_t read(const uint8_t* data) { return (((int16_t)data[0]) - 128) << 8; }
};

struct ReaderPcm16
{
    static int16_t read(const uint8_t* data) { return *(const int16_t*)data; }
};

struct ReaderPcm24
{
    static int16_t read(const uint8_t* data)
    {
        // to avoid unaligned access
        return (int16_t)((uint16_t)data[1] | (uint16_t)data[2] << 8);
    }
};

struct ReaderPcm32
{
    static int16_t read(const uint8_t* data) { return *(const int16_t*)(data + 2); }
};

struct ReaderFloat
{
    static int16_t read(const uint8_t* data) { return floatSampleToInt16(*(const float*)data); }
};

template<typename Reader>
static void convertChannelFrom(const uint8_t* inputData,
                               uint32_t inputSamples,
                               uint32_t bytesPerSample,
                               float sampleRateRatio,
                               uint32_t outputSamples,
                               int16_t* output)
{
    if (sampleRateRatio == 1.0f)
    {
        for (uint32_t outIdx = 0; outIdx < outputSamples; outIdx++)
        {
            output[outIdx] = Reader::read(inputData);
            inputData += bytesPerSample;
        }
        return;
    }

    int16_t sample0 = 0;
    int16_t sample1 = 0;
    int16_t sample2 = 0;
    int16_t sample3 = 0;
    uint32_t loadedIdx = UINT32_MAX;

    for (uint32_t outIdx = 0; outIdx < outputSamples; outIdx++)
    {
        float inPos = (float)outIdx * sampleRateRatio;
        uint32_t inIdx = (uint32_t)inPos;

        if (inIdx != loadedIdx)
        {
            const uint8_t* in = inputData + inIdx * bytesPerSample;

            if (loadedIdx != UINT32_MAX && inIdx == loadedIdx + 1 && inIdx + 2 < inputSamples)
            {
                // one step forward, three of the four samples are already read
                sample0 = sample1;
                sample1 = sample2;
                sample2 = sample3;
                sample3 = Reader::read(in + 2 * bytesPerSample);
            }
            else
            {
                sample1 = Reader::read(in);
                sample0 = inIdx > 0 ? Reader::read(in - bytesPerSample) : sample1;
                sample2 = inIdx + 1 < inputSamples ? Reader::read(in + bytesPerSample) : sample1;
                sample3 =
                  inIdx + 2 < inputSamples ? Reader::read(in + 2 * bytesPerSample) : sample1;
            }
            loadedIdx = inIdx;
        }

        output[outIdx] = interpolateCubic(sample0, sample1, sample2, sample3, inPos - inIdx);
    }
}

static void convertChannel(const uint8_t* inputData,
                           uint32_t inputSamples,
                           uint32_t bytesPerSample,
                           uint16_t sourceFormat,
                           uint16_t sourceBitsPerSample,
                           float sampleRateRatio,
                           uint32_t outputSamples,
                           int16_t* output)
{
    auto convert = [&](auto reader)
    {
        convertChannelFrom<decltype(reader)>(
          inputData, inputSamples, bytesPerSample, sampleRateRatio, outputSamples, output);
    };

    if (sourceFormat == wavFormatFloat)
    {
        convert(ReaderFloat{});
        return;
    }

    if (sourceFormat == wavFormatPCM)
    {
        switch (sourceBitsPerSample)
        {
            case 8: convert(ReaderPcm8{}); return;
            case 16: convert(ReaderPcm16{}); return;
            case 24: convert(ReaderPcm24{}); return;
            case 32: convert(ReaderPcm32{}); return;
            default: break;
        }
    }

    memset(output, 0, outputSamples * sizeof(int16_t)); // unsupported format
}

// zwraca wielkosc w probkach
uint32_t convertAudioData(ConversionConfig& conversionConfig)
{
    uint32_t bytesPerSample =
      (conversionConfig.sourceBitsPerSample / 8) * conversionConfig.sourceChannelCount;

    if (conversionConfig.inputSize < bytesPerSample)
    {
        return 0;
    }

    if (conversionConfig.outPtrL == nullptr)
    {
        return 0;
    }

    uint8_t* inputData = conversionConfig.inputData;
    uint32_t inputSamples = conversionConfig.inputSize / bytesPerSample;
    uint32_t outputSamples =
      inputSamples * conversionConfig.destSampleRate / conversionConfig.sourceSampleRate;

    if (conversionConfig.sourceSampleRate == conversionConfig.destSampleRate &&
        conversionConfig.sourceFormat == wavFormatPCM &&
        conversionConfig.sourceBitsPerSample == 16)
    {
        const int16_t* src = reinterpret_cast<const int16_t*>(inputData);
        int16_t* outL = conversionConfig.outPtrL;
        int16_t* outR = conversionConfig.outPtrR;

        if (conversionConfig.sourceChannelCount == 2)
        {
            if (outR != nullptr && outR != outL)
            {
                for (uint32_t i = 0; i < outputSamples; i++)
                {
                    outL[i] = src[2 * i];
                    outR[i] = src[2 * i + 1];
                }
            }
            else if (outR == outL)
            {
                for (uint32_t i = 0; i < outputSamples; i++)
                {
                    outR[i] = src[2 * i + 1];
                }
            }
            else
            {
                for (uint32_t i = 0; i < outputSamples; i++)
                {
                    outL[i] = src[2 * i];
                }
            }
            return outputSamples;
        }
        else if (conversionConfig.sourceChannelCount == 1)
        {
            for (uint32_t i = 0; i < outputSamples; i++)
            {
                outL[i] = src[i];
            }
            return outputSamples;
        }
    }

    float sampleRateRatio =
      (float)conversionConfig.sourceSampleRate / (float)conversionConfig.destSampleRate;

    if (conversionConfig.outPtrR != conversionConfig.outPtrL)
    {
        convertChannel(inputData,
                       inputSamples,
                       bytesPerSample,
                       conversionConfig.sourceFormat,
                       conversionConfig.sourceBitsPerSample,
                       sampleRateRatio,
                       outputSamples,
                       conversionConfig.outPtrL);
    }

    if (conversionConfig.outPtrR != nullptr)
    {
        inputData = conversionConfig.inputData + conversionConfig.sourceBitsPerSample / 8;
        convertChannel(inputData,
                       inputSamples,
                       bytesPerSample,
                       conversionConfig.sourceFormat,
                       conversionConfig.sourceBitsPerSample,
                       sampleRateRatio,
                       outputSamples,
                       conversionConfig.outPtrR);
    }

    return outputSamples;
}

bool checkSampleValid(const strWavFileHeader& sampleHead)
{
    if ((sampleHead.waveId != WAVEID) ||
        ((sampleHead.numChannels != 1) && (sampleHead.numChannels != 2)) ||
        sampleHead.sampleRate == 0)
    {
        return false;
    }

    if (sampleHead.AudioFormat == wavFormatPCM)
    {
        switch (sampleHead.bitsPerSample)
        {
            case 8:
            case 16:
            case 24:
            case 32: return true;
            default: return false; // unsupported format
        }
    }
    else if (sampleHead.AudioFormat == wavFormatFloat)
    {
        switch (sampleHead.bitsPerSample)
        {
            case 32: return true;
            default: return false;
        }
    }

    return false;
}
