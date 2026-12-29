#ifndef SOURCE_MTSLICEDETECTOR_H_
#define SOURCE_MTSLICEDETECTOR_H_

#include "mtStructs.h"

constexpr uint16_t LOCAL_BUFFER_SIZE = 10240;  // Rozmiar lokalnego buforu tła
constexpr uint16_t INSTANT_BUFFER_SIZE = 2048; // Rozmiar buforu chwilowego

// Po wykryciu peaku często w kolejnych buforach wykrywane są kolejne peaki, ponieważ średnia
// energetyczna nie zdąży wzrosnąć w kolejnych kilku buforach. Wysokoenergetyczne bufory po peaku
// muszą zastąpić niskoenergetyczne bufory tła, aby kolejne wysoko energetyczne bufory nie
// wyróżniały się w odniesieniu do tła, ma to swoją bezwładność określoną w zmiennej
// LAST_DETECTED_DEATH_ZONE
constexpr uint16_t LAST_DETECTED_DEATH_ZONE = LOCAL_BUFFER_SIZE;

// rozmiar bufora dokładnego wyznaczania peaku - oznacza jednocześnie dokładność wyznaczania, ale
// nie można z nią przesadzić ponieważ uśrednianie potrzebuje rozsądnej ilości próbek ( wygładzanie
// statystyczne)
constexpr uint16_t PRECISE_INSTANT_BUFFER_SIZE = 128;
constexpr uint16_t PRECISE_LOCAL_BUFFER_SIZE = INSTANT_BUFFER_SIZE * 6;
// samples of a streamed instrument are read from the card in parts of this size
constexpr uint32_t STREAM_BUFFER_SIZE = 4096;
static_assert(STREAM_BUFFER_SIZE >= INSTANT_BUFFER_SIZE);

class mtSliceDetector
{
  public:
    // streamedInstrument: index of an instrument that is not completely in RAM (addr is not used),
    // -1 if the whole sample is at addr
    void start(int16_t* addr,
               uint32_t len,
               uint16_t* sliceTab,
               uint8_t* sliceNumber,
               int streamedInstrument = -1);
    void update();
    uint8_t getState();
    uint8_t getProgress();

  private:
    const int16_t* getSamples(uint32_t startSample, uint32_t samplesNumber);
    uint32_t preciseDetect(uint32_t position);
    uint32_t calcInstantAverage(const int16_t* samples, uint16_t size); // srednia kwadratow
    uint32_t calcLocalAverage(uint32_t* buf, uint16_t size);
    uint32_t calcLocalVariance(uint32_t* buf, uint32_t average, uint16_t size);
    enum struct detectState
    {
        ended,
        inProgress
    };

    detectState state = detectState::ended;
    uint32_t position = 0;           // pozycja w samplu
    uint8_t averagePositionHead = 0; // pozycja aktualnego bufora chwilowego
    int16_t* address = nullptr;      // adres sampla
    int streamedInstrumentIdx = -1;
    uint32_t streamBufferStart = 0;  // pozycja w samplu pierwszej probki bufora
    uint32_t streamBufferLength = 0; // 0 - bufor pusty
    uint16_t* slice =
      nullptr; // adres tablicy sliców, która jest tablicą wskaźników do adresów w samplu
    uint32_t length = 0;                         // dlugosc sampla
    uint32_t
      instantAverageBuffer[LOCAL_BUFFER_SIZE / INSTANT_BUFFER_SIZE]; // tablica średnich (akumulacja
                                                                     // srednich buforow chwilowych)
    uint32_t localAverage;          // srednia lokalna
    uint32_t currentInstantAverage; // bierząca średnia lokalna
    uint32_t localVariance;         // lokalna wariancja
    uint32_t lastDetected;          // ostatnio wykryty slice
    uint8_t lastBufferFlag;         // flaga ostatniego bufora
    float sensCoeff;                // współczynnik czułośc wykrywania
    uint8_t currentSlice = 0;       // licznik slicow
    uint8_t* sliceNumberToWrite; // wskaznik do zmiennej do której zostanie wpisana liczba slajsów
};

extern mtSliceDetector sliceDetector;

#endif /* SOURCE_MTSLICEDETECTOR_H_ */
