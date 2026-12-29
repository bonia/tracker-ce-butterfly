#include "mtEffectWavetableSmoother.h"
#include <algorithm>

mtEffectWavetableSmoother sampleEditorWavetableSmoother;

void mtEffectWavetableSmoother::setParameter(float& value, int idx)
{
    switch (idx)
    {
        case 0: effectWavetableSmootherParams.windowsNumber = (int)value; break;
        case 1: effectWavetableSmootherParams.windowSize = (int)value; break;
        default: assert(false); break;
    }
}

bool mtEffectWavetableSmoother::startProcess()
{
    if (effectWavetableSmootherParams.windowsNumber == 0 ||
        effectWavetableSmootherParams.windowSize == 0)
    {
        return false;
    }
    const uint32_t windowsNumber = effectWavetableSmootherParams.windowsNumber;

    for (int channel = 0; channel < kChannels; channel++)
    {
        const uint32_t sourceWindows =
          confirmed[channel].selection.length / effectWavetableSmootherParams.windowSize;

        channelParams[channel].sourceWindowMax =
          (sourceWindows > 0) ? std::min(sourceWindows, windowsNumber) - 1 : 0;

        // the first and the last window of the result are the first and the last source window
        channelParams[channel].smoothWindowStep =
          (windowsNumber > 1)
            ? channelParams[channel].sourceWindowMax / (float)(windowsNumber - 1)
            : 0.0f;

        channelParams[channel].dstAddr = processed[channel].selection.addr;
        channelParams[channel].srcAddr = confirmed[channel].selection.addr;
        channelParams[channel].processedSamples = 0;
    }

    length = effectWavetableSmootherParams.windowsNumber * effectWavetableSmootherParams.windowSize;

    state = true;
    return true;
}
int32_t mtEffectWavetableSmoother::processBlock()
{
    if (!state)
        return -1;

    uint32_t dif = length - channelParams[0].processedSamples;
    uint32_t processedBlockLength = dif > 8192 ? 8192 : dif;

    for (int channel = 0; channel < kChannels; channel++)
    {
        ChannelParams& params = channelParams[channel];
        const uint32_t windowSize = effectWavetableSmootherParams.windowSize;
        const uint32_t sourceLength = confirmed[channel].selection.length;

        for (uint32_t i = 0; i < processedBlockLength; i++)
        {
            const uint32_t sampleInWindow = params.processedSamples % windowSize;

            if (sampleInWindow == 0 || i == 0)
            {
                const float position =
                  (params.processedSamples / windowSize) * params.smoothWindowStep;
                params.sourceWindow = std::min((uint32_t)position, params.sourceWindowMax);
                params.nextWindowGain = position - params.sourceWindow;
            }

            const uint32_t sourceIdx = params.sourceWindow * windowSize + sampleInWindow;
            // the selection can be shorter than one window
            float value = (sourceIdx < sourceLength) ? params.srcAddr[sourceIdx] : 0.0f;

            if (params.sourceWindow < params.sourceWindowMax)
            {
                value += params.nextWindowGain * (params.srcAddr[sourceIdx + windowSize] - value);
            }

            params.dstAddr[params.processedSamples] = (int16_t)value;
            params.processedSamples++;
        }
    }

    if (processedBlockLength < 8192)
    {
        state = false;
        for (int channel = 0; channel < kChannels; channel++)
        {
            processed[channel].selection.length =
              channelParams[channel].processedSamples; // redundancy
            processed[channel].area.length =
              confirmed[channel].area.length + (processed[channel].selection.length -
                                                confirmed[channel].selection.length); // redundancy
        }
    }

    return processedBlockLength;
}
bool mtEffectWavetableSmoother::getProcessState()
{
    return state;
}
uint32_t mtEffectWavetableSmoother::getExpectedProcessLength()
{
    return effectWavetableSmootherParams.windowsNumber * effectWavetableSmootherParams.windowSize;
}
