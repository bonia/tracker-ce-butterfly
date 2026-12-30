#include "wavHeaderReader.h"

#include "AudioDataUtilities.h"
#include "check.h"
#include "fake_platform.h"

namespace
{
void put32(std::vector<uint8_t>& out, uint32_t value)
{
    for (int i = 0; i < 4; i++)
        out.push_back(value >> (8 * i));
}
void put16(std::vector<uint8_t>& out, uint16_t value)
{
    out.push_back(value);
    out.push_back(value >> 8);
}
void putId(std::vector<uint8_t>& out, const char* id) { out.insert(out.end(), id, id + 4); }

struct Wav
{
    int channels = 1;
    int bits = 16;
    uint32_t dataSize = 100;     // what the header says
    uint32_t realDataSize = 100; // what is in the file
    int32_t riffError = 0;       // added to the right RIFF size
    bool hasPadding = true;
    bool hasListFirst = false;

    std::vector<uint8_t> build() const
    {
        std::vector<uint8_t> body;
        putId(body, "WAVE");
        if (hasListFirst)
        {
            putId(body, "LIST");
            put32(body, 5);
            body.insert(body.end(), 6, 'x'); // odd size and its padding
        }
        putId(body, "fmt ");
        put32(body, 16);
        put16(body, 1);
        put16(body, channels);
        put32(body, 44100);
        put32(body, 44100 * channels * bits / 8);
        put16(body, channels * bits / 8);
        put16(body, bits);
        putId(body, "data");
        put32(body, dataSize);
        body.insert(body.end(), realDataSize, 1);
        if (hasPadding && realDataSize % 2 == 1)
            body.push_back(0);

        std::vector<uint8_t> file;
        putId(file, "RIFF");
        put32(file, body.size() + riffError);
        file.insert(file.end(), body.begin(), body.end());
        return file;
    }
};

bool read(const std::vector<uint8_t>& file, strWavFileHeader& header, size_t* position = nullptr)
{
    card.addFile("a.wav", file);
    auto [isOpen, handle] = card.openFile("a.wav", FileSystem::kRead, nullptr);
    const bool ok = readHeader(&header, &card, handle);
    if (position != nullptr)
        *position = static_cast<FakeFs::Handle*>(handle)->pos;
    card.closeFile(handle, true);
    return ok;
}
} // namespace

TEST("a plain file is read, and the file is left at the first sample")
{
    strWavFileHeader header;
    size_t position = 0;
    CHECK(read(Wav{ .channels = 2 }.build(), header, &position));
    CHECK_EQ(header.numChannels, 2);
    CHECK_EQ(header.bitsPerSample, 16);
    CHECK_EQ(header.sampleRate, 44100u);
    CHECK_EQ(header.subchunk2Size, 100u);
    CHECK_EQ(position, size_t{ 44 });
    CHECK(checkSampleValid(header));
}

TEST("chunks before the format are skipped, with the padding of an odd size")
{
    strWavFileHeader header;
    size_t position = 0;
    CHECK(read(Wav{ .hasListFirst = true }.build(), header, &position));
    CHECK_EQ(header.subchunk2Size, 100u);
    CHECK_EQ(position, size_t{ 58 });
}

TEST("odd data size without the padding byte at the end")
{
    strWavFileHeader header;
    const Wav wav{ .bits = 24, .dataSize = 99, .realDataSize = 99, .hasPadding = false };
    CHECK(read(wav.build(), header));
    CHECK_EQ(header.subchunk2Size, 99u);
}

TEST("wrong size in the RIFF header")
{
    for (int32_t error : { 8, -36, 1000000, -136 })
    {
        strWavFileHeader header;
        CHECK(read(Wav{ .riffError = error }.build(), header));
        CHECK_EQ(header.subchunk2Size, 100u);
    }
}

TEST("a file that was cut short gives the whole frames it has")
{
    strWavFileHeader header;
    CHECK(read(Wav{ .channels = 2, .dataSize = 4000, .realDataSize = 1002 }.build(), header));
    CHECK_EQ(header.subchunk2Size, 1000u);
    CHECK(read(Wav{ .channels = 2, .dataSize = 0xFFFFFFFF, .realDataSize = 1002 }.build(), header));
    CHECK_EQ(header.subchunk2Size, 1000u);
}

TEST("files that are not WAV are refused, whatever their length")
{
    strWavFileHeader header;
    const std::vector<uint8_t> good = Wav{}.build();
    for (size_t length = 0; length < 44; length++)
        CHECK(!read({ good.begin(), good.begin() + length }, header));

    std::vector<uint8_t> other = good;
    other[8] = 'X';
    CHECK(!read(other, header));
    CHECK_EQ(header.numChannels, 0);
    CHECK(!read(std::vector<uint8_t>(500, 0xFF), header));
}
