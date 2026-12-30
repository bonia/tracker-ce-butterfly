#include "AudioDataUtilities.h"

#include "check.h"

#include <cmath>

namespace
{
struct Output
{
    uint32_t count;
    std::vector<int16_t> left, right;
};

Output convert(std::vector<uint8_t> input, int channels, int bits, int format, uint32_t rate, bool stereoOut)
{
    // the samples behind the output have to stay as they are
    const size_t frames = input.size() / (channels * bits / 8);
    const size_t room = frames * 44100.0 / rate + 8;
    Output out{ 0, std::vector<int16_t>(room, 1234), std::vector<int16_t>(room, 1234) };
    ConversionConfig config{ input.data(),
                             static_cast<uint32_t>(input.size()),
                             out.left.data(),
                             stereoOut ? out.right.data() : nullptr,
                             static_cast<uint16_t>(channels),
                             static_cast<uint16_t>(bits),
                             rate,
                             static_cast<uint16_t>(format),
                             44100 };
    out.count = convertAudioData(config);
    return out;
}

template <typename T>
std::vector<uint8_t> bytes(const std::vector<T>& values)
{
    const uint8_t* begin = reinterpret_cast<const uint8_t*>(values.data());
    return { begin, begin + values.size() * sizeof(T) };
}
} // namespace

TEST("16 bit at the same rate is copied")
{
    const std::vector<int16_t> in = { 0, 1, -1, 32767, -32768, 500 };
    const Output out = convert(bytes(in), 1, 16, wavFormatPCM, 44100, false);
    CHECK_EQ(out.count, 6u);
    for (size_t i = 0; i < in.size(); i++)
        CHECK_EQ(out.left[i], in[i]);
    CHECK_EQ(out.left[6], int16_t{ 1234 });
}

TEST("stereo is split into its channels")
{
    const std::vector<int16_t> in = { 1, 100, 2, 200, 3, 300 };
    const Output out = convert(bytes(in), 2, 16, wavFormatPCM, 44100, true);
    CHECK_EQ(out.count, 3u);
    for (int i = 0; i < 3; i++)
    {
        CHECK_EQ(out.left[i], i + 1);
        CHECK_EQ(out.right[i], (i + 1) * 100);
    }
}

TEST("8, 24 and 32 bit keep the level")
{
    const Output b8 = convert({ 128, 255, 0, 192 }, 1, 8, wavFormatPCM, 44100, false);
    CHECK_EQ(b8.count, 4u);
    CHECK(abs(b8.left[0]) < 256 && b8.left[1] > 32000 && b8.left[2] < -32000);
    CHECK(abs(b8.left[3] - 16384) < 300);

    const Output b24 = convert({ 0, 0, 0x40, 0, 0, 0xC0 }, 1, 24, wavFormatPCM, 44100, false);
    CHECK_EQ(b24.count, 2u);
    CHECK_EQ(b24.left[0], 0x4000);
    CHECK_EQ(b24.left[1], -0x4000);

    const Output b32 = convert(
      bytes(std::vector<int32_t>{ 0x40000000, -0x40000000 }), 1, 32, wavFormatPCM, 44100, false);
    CHECK_EQ(b32.left[0], 0x4000);
    CHECK_EQ(b32.left[1], -0x4000);
}

TEST("float louder than full scale is limited and does not wrap around")
{
    const std::vector<float> in = { 1.2f, -1.5f, 1.0f, -1.0f, 0.5f, 100.0f };
    const Output out = convert(bytes(in), 1, 32, wavFormatFloat, 44100, false);
    CHECK(out.left[0] >= 32766 && out.left[2] >= 32766 && out.left[5] >= 32766);
    CHECK(out.left[1] <= -32767 && out.left[3] <= -32767);
    CHECK(abs(out.left[4] - 16384) <= 1);
}

TEST("another sample rate keeps length, pitch and level")
{
    for (uint32_t rate : { 8000u, 22050u, 48000u, 96000u, 192000u })
    {
        const int frames = 4000;
        std::vector<int16_t> in(frames);
        for (int i = 0; i < frames; i++)
            in[i] = 10000 * sin(2 * M_PI * 400 * i / rate);
        const Output out = convert(bytes(in), 1, 16, wavFormatPCM, rate, false);
        CHECK(std::abs(out.count - frames * 44100.0 / rate) <= 2);
        double error = 0;
        for (uint32_t i = 10; i + 10 < out.count; i++)
            error = std::max(error, std::abs(out.left[i] - 10000 * sin(2 * M_PI * 400 * i / 44100)));
        CHECK(error < 700);
        CHECK_EQ(out.left[out.count], int16_t{ 1234 });
    }
}
