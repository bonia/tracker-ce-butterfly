#ifndef EFFECTOR_COMPLEXSTRETCH_H_
#define EFFECTOR_COMPLEXSTRETCH_H_

#include <stdint.h>

// Changes length and pitch separately with a phase vocoder that starts again at every hit, so
// that attacks stay sharp. Does not depend on the rest of the firmware. Port of the complex-stretch
// crate of Tracker Dock, made to work in small blocks and little memory.
//
// Steps: find hits -> stretch each part between hits (window 4096, hop 1024) -> join the parts
// -> resample when the pitch is changed -> limit peaks above full scale.
class ComplexStretch
{
  public:
    static constexpr int kMaxChannels = 2;
    static constexpr uint32_t kHitSamplesPerCall = 16 * 240; // while finding hits

    struct Config
    {
        const int16_t* input[kMaxChannels];
        int16_t* output[kMaxChannels];
        int channels;
        uint32_t inSamples;
        uint32_t outSamples;
        float pitch; // speed factor, above 1 is higher
        bool looped; // make the end continue into the beginning
        bool onlyHits = false; // stop when the hits are found
    };

    // Memory used while processing, 4 byte aligned. The fast part should be internal RAM. It can
    // have any size from the smallest to the best one, the slow part is used for what does not fit
    static uint32_t getFastMemorySize();
    static uint32_t getBestFastMemorySize(int channels);
    static uint32_t getSlowMemorySize(uint32_t inSamples);

    void init(const Config& config, void* fastMemory, uint32_t fastSize, void* slowMemory);

    // does a small part of the work, returns number of samples written (may be 0)
    uint32_t process();
    bool isFinished() const { return stage == Stage::kFinished; }

    // positions of hits in the input, with its beginning and its end. Stored in the slow memory
    const uint32_t* getEdges() const { return edges; }
    uint32_t getEdgeCount() const { return edgeCount; }

    struct Complex
    {
        float re;
        float im;
    };

  private:
    enum class Stage
    {
        kFindLoopStart,
        kFindHits,
        kNextPart,
        kStretchPart,
        kFinished
    };

    struct Fast;
    struct Slow;

    // finding hits
    void startAnalysis(uint32_t extension);
    void analyseFrames(uint32_t begin, uint32_t end);
    uint32_t pickHits(uint32_t* found);
    void findLoopStart();
    void setEdges();
    void prepareOutput();

    // stretching
    uint32_t toStretched(uint32_t inputPosition) const;
    bool startPart();
    void stretchHop();
    void loadWindow(uint32_t start, int channel);
    void findPeaks();
    void continuePhases(uint32_t earlier);
    void loadContinued(int channel);
    void overlapAdd(int channel);
    void emitPart();

    // output
    void pushStretched(const float* const* block, uint32_t count);
    void resample(const float* const* block, uint32_t count);
    void limit(const float* frame);
    void writeFrame(uint32_t needed);
    void finishStream();
    void matchLoopGain();
    uint32_t outputIndex(uint32_t position) const;

    Config config;
    Fast* fast;
    Slow* slow;
    float* rises;
    uint32_t* edges;

    // in the fast memory if they fit
    float* powers;
    float* lastLevels; // same place as powers, only used while finding hits
    float (*delayed)[kMaxChannels];
    float* sum[kMaxChannels];

    Stage stage;
    bool resampling;
    double ratio;       // stretched length / input length
    uint32_t stretched; // length before resampling

    // finding hits
    uint32_t extension; // input repeated on both sides
    uint32_t analysedLength;
    uint32_t frame;
    uint32_t frameCount;
    uint32_t analysedUntil;
    uint32_t first; // the input is read from here when looped
    uint32_t edgeCount;
    uint32_t part;

    // current part
    uint32_t partFrom;   // in the input, relative to first
    uint32_t partLength; // in the input
    uint32_t partFrames; // in the result
    uint32_t partTotal;  // with the fade out
    uint32_t partKeep;   // copied without changes
    bool partFadesIn;
    uint32_t hopPosition;
    uint32_t latest; // which one of the last two spectrums and sets of turns is the newest

    // output
    uint32_t streamPosition;
    uint32_t outputStart;
    uint64_t resampleCenter; // 32.32 fixed point
    uint64_t resampleStep;
    uint32_t resampleFed;
    uint32_t resampleMade;
    int32_t resampleReach;

    uint32_t limiterFed;
    uint32_t limiterMade;
    uint32_t limiterFirst; // queue of peaks
    uint32_t limiterCount;
    uint32_t limiterHeld;
    uint32_t limiterSum;
    float gainAtStart;
    float gainAtEnd;
};

#endif /* EFFECTOR_COMPLEXSTRETCH_H_ */
