#include "FileBrowser.h"

#include "check.h"
#include "fake_fs.h"

namespace
{
struct Browser
{
    FakeFs fs;
    char names[4096];
    char* list[64];
    char selection[64];
    FileBrowserData data{};
    FileBrowser browser;

    Browser()
    {
        fs.addFile("Samples/Drums/kick.wav", "x");
        fs.addFile("Samples/Drums/Snare.wav", "x");
        fs.addFile("Samples/Drums/readme.txt", "x");
        fs.addFolder("Samples/Bass");
        fs.addFolder("Projects");
        data.mode = kSamplesBrowser;
        data.selectionEnabled = true;
        data.maxFileNameLen = kMaxFileNameLen;
        data.maxBrowserListLen = 64;
        data.fileNamesBuffer = names;
        data.fileNamesBufferSize = sizeof(names);
        data.defaultPath = "";
        data.browserList = list;
        data.selectionList = selection;
    }
    void open(const char* path)
    {
        strcpy(data.currentPath, path);
        data.browserListPosition = 0;
        browser.start(&fs, &data);
    }
    std::string shown()
    {
        std::string out;
        for (int i = 0; i < data.browserListLength; i++)
            out += (i > 0 ? "|" : "") + std::string(data.browserList[i]);
        return out;
    }
    std::string current() { return data.browserList[data.browserListPosition]; }
};
} // namespace

TEST("folders come first, then the files of the wanted type, sorted")
{
    Browser b;
    b.open("");
    CHECK_STR(b.shown(), "/Projects|/Samples");
    b.open("Samples/Drums");
    CHECK_STR(b.shown(), "/..|kick.wav|Snare.wav");
    CHECK(!b.browser.isFolderSelected());
    b.data.browserListPosition = 1;
    CHECK(!b.browser.isFolderSelected());
    CHECK(b.browser.isPositionOnSelectionList());
}

TEST("into a folder and back, step by step")
{
    Browser b;
    b.open("");
    b.data.browserListPosition = 1;
    b.browser.browse();
    CHECK_STR(b.data.currentPath, "Samples");
    b.data.browserListPosition = 2;
    CHECK_STR(b.current(), "/Drums");
    b.browser.browse();
    CHECK_STR(b.data.currentPath, "Samples/Drums");
    b.browser.browse();
    CHECK_STR(b.data.currentPath, "Samples");
    CHECK_STR(b.current(), "/Drums"); // the folder that was left is selected
    b.data.browserListPosition = 0;
    b.browser.browse();
    CHECK_STR(b.data.currentPath, "");
    CHECK_STR(b.current(), "/Samples");
}

TEST("a slash at the end of the path does not take an extra step")
{
    Browser b;
    b.open("Samples/Drums/");
    b.browser.browse();
    CHECK_STR(b.data.currentPath, "Samples");
    CHECK_STR(b.current(), "/Drums");
    b.open("Samples/");
    b.browser.browse();
    CHECK_STR(b.data.currentPath, "");
    CHECK_STR(b.current(), "/Samples");
}

TEST("file types")
{
    CHECK(FileBrowser::checkFilenameExtension("a.WAV", "wav"));
    CHECK(!FileBrowser::checkFilenameExtension("a.wa", "wav"));
}
