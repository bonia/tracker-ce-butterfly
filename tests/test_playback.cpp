#include "check.h"
#include "config.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <tuple>

#define private public
#define protected public
#include "play_memory.h"
#undef private
#undef protected

strMtProject mtProject;

namespace
{
constexpr int kLength = 20000;
audio_block_t blocks[8];

struct Voice
{
    // Sample with room around it: a read outside gives a value that no sample has
    std::vector<int16_t> memory = std::vector<int16_t>(kLength + 4096, -30000);
    int16_t* sample = memory.data() + 2048;
    alignas(16) char room[sizeof(AudioPlayMemory)] = {};
    AudioPlayMemory& voice = *reinterpret_cast<AudioPlayMemory*>(room);

    Voice(int start, int loop1, int loop2, float pitch, bool reverse)
    {
        AudioStream::initialize_memory(blocks, 8);
        for (int i = 0; i < kLength; i++)
            sample[i] = i;
        voice.next = sample;
        voice.currentStartAddress = sample;
        voice.currentSampleLength = kLength;
        voice.length = kLength;
        voice.playing = 1;
        voice.voiceIndex = -1;
        voice.constrainsInSamples = { static_cast<uint32_t>(loop2 - loop1),
                                      static_cast<uint32_t>(loop1),
                                      static_cast<uint32_t>(loop2),
                                      kLength,
                                      0 };
        voice.pitchControl = pitch;
        voice.iPitchCounter = start;
        voice.enableInterpolation = true;
    }

    // Plays, and returns false if the sound has stopped. The output is the position in the sample.
    bool play(audio_block_t* (AudioPlayMemory::*update)(), int count, std::vector<int>& out)
    {
        for (int i = 0; i < count; i++)
        {
            audio_block_t* block = (voice.*update)();
            if (block == nullptr)
                return false;
            out.insert(out.end(), block->data, block->data + AUDIO_BLOCK_SAMPLES);
            AudioStream::release(block);
        }
        return voice.playing != 0;
    }
};

struct Mode
{
    const char* name;
    audio_block_t* (AudioPlayMemory::*update)();
    bool reverse;
};
const Mode loops[] = {
    { "forward", &AudioPlayMemory::updateLoopForwardNormal, false },
    { "forward, reverse", &AudioPlayMemory::updateLoopForwardReverse, true },
    { "backward", &AudioPlayMemory::updateLoopBackwardNormal, false },
    { "backward, reverse", &AudioPlayMemory::updateLoopBackwardReverse, true },
    { "pingpong", &AudioPlayMemory::updateLoopPingPongNormal, false },
    { "pingpong, reverse", &AudioPlayMemory::updateLoopPingPongReverse, true },
};
} // namespace

TEST("a loop plays on without end, stays in the loop and keeps moving")
{
    for (const Mode& mode : loops)
        for (float pitch : { 0.06f, 0.25f, 0.5f, 1.0f, 1.37f, 4.0f, 11.9f })
            for (auto [loop1, loop2] : { std::pair{ 5000, 9000 }, { 1, 9000 }, { 5000, 5300 } })
            {
                Voice v(mode.reverse ? kLength - 1 : 100, loop1, loop2, pitch, mode.reverse);
                std::vector<int> start, out;
                // far enough to be in the loop, however slow
                const int blocksToLoop = (kLength + 2 * (loop2 - loop1)) / pitch / AUDIO_BLOCK_SAMPLES + 2;
                const bool plays = v.play(mode.update, blocksToLoop, start) && v.play(mode.update, 200, out);

                int lowest = 99999, highest = -99999, longestStill = 0, still = 0;
                for (size_t i = 0; i < out.size(); i++)
                {
                    lowest = std::min(lowest, out[i]);
                    highest = std::max(highest, out[i]);
                    still = i > 0 && out[i] == out[i - 1] ? still + 1 : 0;
                    longestStill = std::max(longestStill, still);
                }
                const bool ok = plays && lowest >= loop1 - 1 - 2 * pitch && highest <= loop2 + 1 + 2 * pitch &&
                                longestStill <= 2 / pitch + 3;
                if (!ok)
                {
                    printf("    %s, pitch %.2f, loop %d-%d: plays %d, heard %d-%d, stood still for %d\n",
                           mode.name, pitch, loop1, loop2, plays, lowest, highest, longestStill);
                    CHECK(ok);
                }
            }
}

TEST("a loop from the very start of the sample does not end in silence")
{
    // the start of the loop is 0 for a short sample with the loop points as they are by default
    for (const Mode& mode : loops)
        for (float pitch : { 0.3f, 1.0f, 2.5f })
        {
            Voice v(mode.reverse ? 900 : 10, 0, 1000, pitch, mode.reverse);
            std::vector<int> out;
            if (!v.play(mode.update, 300, out))
            {
                printf("    %s, pitch %.1f stopped\n", mode.name, pitch);
                CHECK(false);
            }
        }
}

TEST("a loop shorter than one step of a high note is not left")
{
    for (const Mode& mode : loops)
        for (float pitch : { 3.3f, 11.9f })
            for (int loop1 : { 0, 1, 50, 9000 })
                for (int size : { 2, 3, 5, 8, 11, 12, 13, 20 })
                {
                    Voice v(mode.reverse ? loop1 + size + 30 : loop1, loop1, loop1 + size, pitch, mode.reverse);
                    std::vector<int> start, out;
                    const bool plays = v.play(mode.update, 10, start) && v.play(mode.update, 200, out);
                    const auto [low, high] = std::minmax_element(out.begin(), out.end());
                    if (!plays || *low < loop1 - 1 || *high > loop1 + size + 1)
                    {
                        printf("    %s, pitch %.1f, loop %d+%d\n", mode.name, pitch, loop1, size);
                        CHECK(false);
                    }
                }
}

TEST("table of note pitches")
{
    AudioPlayMemory::initNotesLookup(false);
    CHECK(std::abs(AudioPlayMemory::notes[60] - 1.0f) < 0.001f);
    CHECK(std::abs(AudioPlayMemory::notes[72] - 2.0f) < 0.001f);
    CHECK(std::abs(AudioPlayMemory::notes[48] - 0.5f) < 0.001f);
}
