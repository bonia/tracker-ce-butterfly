#include "SdPaths.h"
#include "SdTextFile.h"
#include "util_string.h"

#include "check.h"
#include "fake_fs.h"

TEST("a whole file is read, and one that is too long is cut")
{
    FakeFs fs;
    fs.addFile("System/a.txt", "hello");
    char buffer[16];
    size_t length = 0;
    CHECK(SdTextFile::readAll(&fs, "/System/a.txt", buffer, sizeof(buffer), &length));
    CHECK_STR(buffer, "hello");
    CHECK_EQ(length, size_t{ 5 });
    CHECK(SdTextFile::readAll(&fs, "/System/a.txt", buffer, 4));
    CHECK_STR(buffer, "hel");
    CHECK(!SdTextFile::readAll(&fs, "/System/none.txt", buffer, sizeof(buffer)));
    CHECK_EQ(fs.openHandles, 0);
}

TEST("sections of a text file")
{
    FakeFs fs;
    fs.addFile("t.txt", "# comment\r\n[one]\r\nfirst\r\n\r\nsecond\r\n\r\n[two] \r\nother\n[empty]\n[on]\nx");
    char buffer[64];
    CHECK(SdTextFile::readSection(&fs, "t.txt", "one", buffer, sizeof(buffer)));
    CHECK_STR(buffer, "first\n\nsecond");
    CHECK(SdTextFile::readSection(&fs, "t.txt", "two", buffer, sizeof(buffer)));
    CHECK_STR(buffer, "other");
    CHECK(SdTextFile::readSection(&fs, "t.txt", "on", buffer, sizeof(buffer)));
    CHECK_STR(buffer, "x");
    CHECK(!SdTextFile::readSection(&fs, "t.txt", "empty", buffer, sizeof(buffer)));
    CHECK(!SdTextFile::readSection(&fs, "t.txt", "three", buffer, sizeof(buffer)));
    CHECK(SdTextFile::readSection(&fs, "t.txt", "one", buffer, 4));
    CHECK_STR(buffer, "fir");
    CHECK_EQ(fs.openHandles, 0);
}

TEST("a random word is a whole word that can be a file name")
{
    FakeFs fs;
    fs.addFile("w.txt", "alpha\nbe/ta\r\ngamma\n");
    for (uint32_t seed = 0; seed < 100; seed++)
    {
        char word[16];
        CHECK(SdTextFile::readRandomWord(&fs, "w.txt", seed, word, sizeof(word)));
        const std::string w = word;
        CHECK(w == "alpha" || w == "beta" || w == "gamma");
    }
}

TEST("the system folder is the visible one, then the hidden one, then a new one")
{
    FakeFs fs;
    fs.addFolder(".system");
    SdPaths::resetCache();
    CHECK_STR(SdPaths::themesDir(&fs), "/.system/Themes");
    fs.addFolder("System");
    CHECK_STR(SdPaths::themesDir(&fs), "/.system/Themes"); // until the card is mounted again
    SdPaths::resetCache();
    CHECK_STR(SdPaths::themesDir(&fs), "/System/Themes");

    FakeFs empty;
    SdPaths::resetCache();
    CHECK_STR(SdPaths::systemRoot(&empty), "/System");
    CHECK(empty.exists("System"));
}

TEST("folders are made with their parents")
{
    FakeFs fs;
    CHECK(SdPaths::ensureDir(&fs, "/a/b//c/"));
    CHECK_STR(fs.listing(), "a/ a/b/ a/b/c/");
}

TEST("version of the content of the card")
{
    FakeFs fs;
    SdPaths::resetCache();
    CHECK(!SdPaths::isSystemContentCurrent(&fs));
    fs.addFile("System/version.txt", "20200101\n");
    CHECK(!SdPaths::isSystemContentCurrent(&fs));
    fs.addFile("System/version.txt", std::to_string(SdPaths::kExpectedSdContentVersion));
    CHECK(SdPaths::isSystemContentCurrent(&fs));
}

TEST("file extensions")
{
    CHECK(hasFileExtension("a.WAV", "wav"));
    CHECK(!hasFileExtension("a.wav.bak", "wav"));
}
