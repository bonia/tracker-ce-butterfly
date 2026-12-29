#ifndef EFFECTOR_GRAINSEARCH_H_
#define EFFECTOR_GRAINSEARCH_H_

#include "stretchMethods.h"

#include <stdint.h>

// Places grains for the Smooth method. A grain begins at every hit, exactly where the hit belongs
// in the result, so the rhythm is kept. The sound between two hits is stretched with more grains,
// which are moved to where they look most like the end of the previous one and never contain a hit.
// Does not depend on the rest of the firmware.
class GrainSearch
{
  public:
    static constexpr uint32_t kMinInput = 2400;
    static constexpr uint32_t kMinGrain = 441;

    // bytes of 2 byte aligned memory used while searching, internal RAM is faster
    static uint32_t getWorkSize(const GrainReader& grains);
    static uint32_t getMaxGrains(const GrainReader& grains, uint32_t edgeCount);

    // Both channels share the result. The input has to be at least kMinInput long and grains at
    // least kMinGrain. edges are the hits, with the beginning and the end of the input
    void init(const GrainReader& grains,
              const int16_t* left,
              const int16_t* right,
              const uint32_t* edges,
              uint32_t edgeCount,
              void* work,
              GrainReader::Grain* placed);

    // does a part of the work, returns number of samples of the result that got ready
    uint32_t process();
    bool isFinished() const { return part + 1 >= edgeCount; }
    uint32_t getCount() const { return count; }

  private:
    enum class Step
    {
        kLoad,
        kCoarse, // every 8th position on a simplified sound
        kFine    // the ones around the best
    };

    uint32_t toResult(uint32_t edge) const;
    void startPart();
    bool load();
    void startSearch(Step step, uint32_t from, uint32_t to);
    int32_t inputAt(int32_t index) const;
    int32_t smoothInputAt(int32_t index) const;
    template <typename Source>
    bool loadPattern(int16_t* pattern, uint32_t length, uint32_t distance, Source source) const;
    void compare(const int16_t* pattern, uint32_t length, const int16_t* sound);

    GrainReader grains;
    const int16_t* left;
    const int16_t* right;
    const uint32_t* edges;
    uint32_t edgeCount;
    GrainReader::Grain* placed;
    uint32_t count;

    int16_t* pattern; // end of the previous grain, weighted
    int16_t* sound;   // where the next grain may begin
    int16_t* coarsePattern;
    int16_t* coarseSound;

    // between two hits
    uint32_t part;
    uint32_t partBegin; // in the result
    uint32_t partEnd;
    uint32_t partGrains;
    uint32_t partOverlap;
    uint32_t attack; // start of the hit, not repeated
    uint32_t grain;

    // current grain
    Step step;
    uint32_t begin;
    uint32_t firstStart;
    uint32_t offsets; // number of positions to compare
    uint32_t offset;
    uint32_t lastOffset;
    uint32_t bestOffset;
    float bestMatch;
    int64_t energy;
};

#endif /* EFFECTOR_GRAINSEARCH_H_ */
