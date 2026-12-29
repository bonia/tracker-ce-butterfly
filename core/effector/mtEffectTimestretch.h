#ifndef EFFECTOR_MTEFFECTTIMESTRETCH_H_
#define EFFECTOR_MTEFFECTTIMESTRETCH_H_

#include "complexStretch.h"
#include "grainSearch.h"
#include "mtEffect.h"
#include "stretchMethods.h"

// SOLA algorithm. Performs time scaling for sample data given in 'input',
// write result to 'output'.
class SOLA
{
  private:
    int16_t* output;
    const int16_t* input;
    uint32_t inSamples;
    uint32_t outSamples;
    const int16_t* seqOffset;
    uint32_t sequenceSize;
    uint32_t sequenceSkip;
    uint32_t flatSize;
    uint32_t overlapSize;
    uint32_t seekWindow;

    void processOverlap(int16_t* output,
                        const int16_t* inputPrev,
                        const int16_t* inputNew,
                        uint32_t outSamples);

  public:
    void init(int16_t* output,
              const int16_t* input,
              uint32_t inSamples,
              uint32_t outSamples,
              uint32_t sequenceSize);

    // process a single sequence/granule, returns number of samples processed, 0 if finished
    uint32_t processSequence();
};

class mtEffectTimestretch : public mtEffect
{
    virtual int32_t processBlock() override;
    virtual bool getProcessState() override;

  protected:
    enum class Method
    {
        kSola,
        kGrain,
        kSmooth, // grains begin at hits, joints between them are moved to where they fit
        kAmiga,
        kRepitch,
        kComplex
    };

    Method method = Method::kSola;
    uint32_t targetSamples;
    uint32_t sequenceSize;
    int8_t pitch = 0; // semitones, used by the grain methods and kComplex
    float amigaRate;  // Hz
    uint32_t amigaGrainSize;

    virtual bool startProcess() override;

  private:
    struct ChannelParams
    {
        SOLA sola;
        GrainReader grains;
        GrainStretch grain;
        AmigaStretch amiga;
        RepitchStretch repitch;
        int16_t* srcAddr;
        int16_t* dstAddr;
    };

    bool usesGrains() const;
    void startGrains();
    void startGrainReading();
    void startPlacing();
    uint32_t placeGrains();
    void startComplex();
    void finish();

    ChannelParams channelParams[kChannels];
    ComplexStretch complex;
    bool isComplexMono = false;

    enum class GrainStage
    {
        kFindHits,
        kPlace,
        kRead
    };
    GrainStage grainStage = GrainStage::kRead;
    GrainSearch search;
    GrainReader::Grain* placedGrains;
    uint32_t grainSamples; // length before the pitch is changed
    uint32_t analysedSamples;

    uint32_t length;

    uint32_t processedSamples = 0;
    bool finished = false;

    int seekBestOverlap(const int16_t* input_prev, const int16_t* input_new);
    void processOverlap(int16_t* output, const int16_t* input_prev, const int16_t* input_new);
    void initSOLA(int16_t* output, const int16_t* input, uint32_t inSamples, uint32_t outSamples);
    void processSOLA();
};

class mtEffectTimestretchBeat : public mtEffectTimestretch
{
  public:
    enum Params
    {
        TEMPO,
        STEPS,
        METHOD,
        PITCH, // Rate for Amiga
        GRAIN  // Cycle for Amiga
    };

    virtual void setParameter(float& value, int idx) override;
    virtual bool startProcess() override;
    virtual uint32_t getExpectedProcessLength() override;

  private:
    uint16_t tempo;
    uint16_t steps;
    float granuleDiv;
};

class mtEffectTimestretchNote : public mtEffectTimestretch
{
  public:
    enum Params
    {
        LENGTH,
        GRANULE_SIZE
    };

    virtual void setParameter(float& value, int idx) override;
    virtual bool startProcess() override;
    virtual uint32_t getExpectedProcessLength() override;

  private:
    float targetLength;
    uint16_t granuleSize;
};

extern mtEffectTimestretchBeat sampleEditorTimestretchBeat;
extern mtEffectTimestretchNote sampleEditorTimestretchNote;

#endif /* EFFECTOR_MTEFFECTTIMESTRETCH_H_ */
