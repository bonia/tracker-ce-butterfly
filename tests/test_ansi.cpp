#include "infoViewer/AnsiRenderer.h"

#include "check.h"

#include <cstdlib>
#include <string>

namespace
{
std::vector<AnsiRenderer::Cell> grid(AnsiRenderer::kMaxCols * AnsiRenderer::kMaxRows);

AnsiRenderer::ParseResult parse(const std::string& text)
{
    // a buffer of the exact size, so that reading past it is noticed
    std::vector<uint8_t> data(text.begin(), text.end());
    return AnsiRenderer::parse(data.data(), data.size(), grid.data(), grid.size());
}
std::string row(const AnsiRenderer::ParseResult& result, int index, int length)
{
    std::string out;
    for (int i = 0; i < length; i++)
        out += grid[index * result.cols + i].ch;
    return out;
}
} // namespace

TEST("lines and colours")
{
    const auto result = parse("ab\r\n\x1b[31mc\x1b[0md");
    CHECK_EQ(result.cols, 80);
    CHECK_EQ(result.rows, 2);
    CHECK_STR(row(result, 0, 2), "ab");
    CHECK_STR(row(result, 1, 2), "cd");
    CHECK_EQ(grid[80].attr & 0x0F, 1);
    CHECK_EQ(grid[81].attr & 0x0F, 7);
}

TEST("the cursor stays inside the picture")
{
    parse("\x1b[999;999Hx\x1b[999Ay\x1b[999Dz\x1b[999Bq\x1b[99999999999Cw");
    std::string many;
    for (int i = 0; i < 3000; i++)
        many += "x\n";
    CHECK(parse(many).rows <= AnsiRenderer::kMaxRows);
}

TEST("description at the end of the file")
{
    std::string sauce(128, '\0');
    memcpy(&sauce[0], "SAUCE00", 7);
    sauce[96] = 90;
    memcpy(&sauce[106], "IBM VGA", 7);
    const std::string file = std::string("hi\x1a") + sauce;
    AnsiRenderer::SauceInfo info;
    CHECK_EQ(AnsiRenderer::parseSauce(reinterpret_cast<const uint8_t*>(file.data()), file.size(), info),
             size_t{ 2 });
    CHECK(info.present);
    CHECK_EQ(info.width, 90);
    CHECK_STR(info.fontName, "IBM VGA");
}

TEST("any bytes can be opened")
{
    srand(1);
    const char special[] = "\x1b[;0123456789mHABCDJKsu\n\r";
    std::vector<uint8_t> font(AnsiRenderer::kFontBytes, 0xAA);
    std::vector<uint16_t> pixels(AnsiRenderer::kViewportWidth * AnsiRenderer::kGlyphHeight);
    for (int i = 0; i < 300; i++)
    {
        std::string text;
        for (int k = rand() % 400; k > 0; k--)
            text += rand() % 3 ? special[rand() % (sizeof(special) - 1)] : static_cast<char>(rand());
        const auto result = parse(text);
        CHECK(result.cols > 0 && result.cols <= AnsiRenderer::kMaxCols);
        CHECK(result.rows > 0 && result.rows <= AnsiRenderer::kMaxRows);
        for (int r : { 0, result.rows - 1, result.rows })
            AnsiRenderer::renderRowRgb565(
              grid.data(), result.cols, result.rows, r, font.data(), pixels.data());
    }
}
