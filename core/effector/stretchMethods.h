#ifndef EFFECTOR_STRETCHMETHODS_H_
#define EFFECTOR_STRETCHMETHODS_H_

#include <stdint.h>

// Time stretching methods that do not depend on the rest of the firmware, so they can also be
// built and checked on a PC. Each instance handles one channel.

// Input stretched with the same grains as SOLA, but readable from any position. This lets the
// result be resampled without storing it first. The last grains are moved so that they do not run
// out of input, SOLA leaves silence there.
class GrainReader
{
  public:
    void init(const int16_t* input, uint32_t inSamples, uint32_t outSamples, uint32_t grainSize);

    struct Grain
    {
        uint32_t begin;   // in the result
        uint32_t start;   // in the input, belongs to begin
        uint32_t overlap; // length of the crossfade before begin
    };
    // use these grains instead of the regular ones, the first begins at 0
    void setPlaced(const Grain* placed, uint32_t count);

    void read(int16_t* destination, uint32_t from, uint32_t count) const;

  private:
    friend class GrainSearch;

    void readPlaced(int16_t* destination, uint32_t from, uint32_t count) const;
    uint32_t getStart(uint32_t grain) const;
    int32_t inputAt(uint32_t index) const;

    const Grain* placed;
    uint32_t placedCount;

    const int16_t* input;
    uint32_t inSamples;
    uint32_t outSamples;
    uint32_t hop;     // distance between grains in the result
    uint32_t skip;    // distance between grains in the input
    uint32_t flat;    // part of the hop before the crossfade
    uint32_t overlap; // length of the crossfade
};

class GrainStretch
{
  public:
    void init(int16_t* output, const GrainReader& grains, uint32_t outSamples);

    // returns number of samples written, 0 if finished
    uint32_t process(uint32_t maxSamples);

  private:
    GrainReader grains;
    int16_t* output;
    uint32_t outSamples;
    uint32_t position;
};

// Reads between samples with a windowed sinc. The table and the window are shared, so only one
// user at a time.
namespace RepitchKernel
{
constexpr int32_t kWindowSize = 1024;

// speed is input samples per output sample. Returns number of input samples used on each side
int32_t build(float speed);
// value at sample + fraction / 2^32
float read(const int16_t* sample, uint32_t fraction, int32_t reach);
// internal RAM on the original Tracker, for the input which is being read
int16_t* getWindow();
}

// Old 8 bit sampler: the sound is reduced to a low sample rate and 8 bits, every value is held
// until the next one, and grains of a fixed length are crossfaded at a fixed interval.
// Defaults were measured from the Amigo plugin: 22168 Hz and 26.7 ms
class AmigaStretch
{
  public:
    void init(int16_t* output,
              const int16_t* input,
              uint32_t inSamples,
              uint32_t outSamples,
              float rate,
              uint32_t grainSize);

    // returns number of samples written, 0 if finished
    uint32_t process(uint32_t maxSamples);

  private:
    static constexpr uint32_t kBlock = 256;

    uint32_t grainSource(uint32_t grain) const;
    void readReduced(int16_t* destination, uint32_t from, uint32_t count) const;

    int16_t* output;
    const int16_t* input;
    uint32_t inSamples;
    uint32_t outSamples;
    uint32_t position;
    uint32_t hop;
    uint32_t fadeStart;
    uint32_t fadeEnd;
    uint64_t period; // of the low rate in input samples, 32.32 fixed point
    int32_t reach;
};

// Changes the playback speed, so the pitch follows the length.
class RepitchStretch
{
  public:
    void init(int16_t* output, const int16_t* input, uint32_t inSamples, uint32_t outSamples);
    // changes the pitch of grains, stretched is their length
    void init(int16_t* output, const GrainReader& grains, uint32_t stretched, uint32_t outSamples);

    // returns number of samples written, 0 if finished
    uint32_t process(uint32_t maxSamples);

  private:
    GrainReader grains;
    int16_t* output;
    const int16_t* input; // nullptr when reading from grains
    uint32_t inSamples;
    uint32_t outSamples;
    uint32_t position;
    uint64_t source; // 32.32 fixed point
    uint64_t step;   // 32.32 fixed point
    int32_t reach;   // input samples used on each side
};

#endif /* EFFECTOR_STRETCHMETHODS_H_ */
