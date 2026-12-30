#include "check.h"
#include "fake_platform.h"

#define private public
#define protected public
#include "ProjectSave.h"
#include "VoiceStreamManager.h"
#include "fileManager.h"
#include "fileTransfer.h"
#undef private
#undef protected
#include "fileManagerDefs.h"

strMtProject mtProject;
cFileTransfer fileTransfer;
uint8_t externalRamFileManagerSrcBuff[READ_WRITE_BUFOR_SIZE];

namespace
{
constexpr uint32_t kFrames = 100000;
bool hasError;
char streamPath[256];

uint8_t soundByte(uint32_t i) { return static_cast<uint8_t>(i * 7 + (i >> 8)); }
} // namespace

// ---- What saving a project calls, on the card in memory
void cFileManager::stopOperationWithError(uint8_t) { hasError = true; }
bool cFileManager::isInstrumentStereo(int) { return false; }
void cFileManager::writeInstrumentToFileStruct(strInstrument* source, strInstrumentFile* file)
{
    memset(static_cast<void*>(file), 0, sizeof(*file));
    file->instrumentDataAndHeader.instrHeader.id_file[0] = 'T';
    file->instrumentDataAndHeader.instrHeader.id_file[1] = 'I';
    file->instrumentDataAndHeader.instrHeader.size = sizeof(strInstrument);
    file->instrumentDataAndHeader.instrument = *source;
}
char* VoiceStreamManager::getInstrumentStreamPath(int) { return streamPath; }
bool VoiceStreamManager::setupInstrumentStream(int idx, const char* path, uint32_t offset, uint32_t, bool)
{
    const std::string copy = path; // it can be the same memory
    strcpy(streamPath, copy.c_str());
    mtProject.sampleMemory[idx].fileDataOffset = offset;
    return true;
}
uint8_t cFileTransfer::copyFile(const char* from, const char* to)
{
    if (!card.exists(from))
        return fileTransferFileNoExist;
    card.addFile(to, card.data(from));
    return fileTransferEnd;
}
uint8_t cFileTransfer::loadFileToMemory(const char* path, uint8_t* out, uint32_t size, uint8_t)
{
    if (!card.exists(path))
        return fileTransferFileNoExist;
    const auto& data = card.data(path);
    memcpy(out, data.data(), std::min<size_t>(size, data.size()));
    return fileTransferEnd;
}
uint8_t cFileTransfer::saveInstrumentStructToInstrumentFile(
  uint8_t* memory, uint32_t size, char* path, uint32_t*)
{
    if (!card.exists(path))
        card.addFile(path, std::vector<uint8_t>{});
    auto& data = card.data(path);
    data.resize(std::max<size_t>(data.size(), size));
    memcpy(data.data(), memory, size);
    return fileTransferEnd;
}

namespace
{
struct Result
{
    bool isDone;
    bool hasSound; // the stream still leads to the whole sound
};

// Saves a project whose first instrument is played from its file on the card
Result save(const char* oldName, const char* newName, bool oldFormat, long freeBytes = -1)
{
    card = FakeFs{};
    hasError = false;
    FileManagerOperation::init(&card);
    memset(static_cast<void*>(&mtProject), 0, sizeof(mtProject));
    strcpy(newFileManager.currentProjectPatch, "Projects");
    strcpy(newFileManager.currentProjectName, "Song");

    strInstrument& instrument = mtProject.instrument[0];
    instrument.isActive = 1;
    strcpy(instrument.sample.file_name, newName);
    instrument.sample.length = kFrames;
    mtProject.sampleMemory[0].isStreamed = true;

    strInstrumentFile header;
    newFileManager.writeInstrumentToFileStruct(&instrument, &header);
    uint32_t offset = sizeof(header);
    if (oldFormat)
    {
        offset -= 4;
        header.instrumentDataAndHeader.instrHeader.size -= 4;
    }
    std::vector<uint8_t> file(offset + kFrames * 2);
    memcpy(file.data(), &header, offset);
    for (uint32_t i = 0; i < kFrames * 2; i++)
        file[offset + i] = soundByte(i);
    const std::string path = std::string("Projects/Song/instruments/1 ") + oldName + ".pti";
    card.addFile(path, file);
    strcpy(streamPath, path.c_str());
    mtProject.sampleMemory[0].fileDataOffset = offset;
    card.freeBytes = freeBytes;

    ProjectSave saver;
    char** list = new char*[kSampleInstrumentsCount] {}; // the saver deletes it
    list[0] = new char[64];
    strcpy(list[0], oldName);
    saver.isIncrementalSave = true;
    saver.existingInstrumentsList = list;
    uint8_t step = 0;
    bool isDone = false;
    for (int i = 0; i < 50 && !isDone && !hasError; i++)
        isDone = saver.copyInstruments(0, step);

    saver.clearExistingInstrumentList();

    bool hasSound = card.exists(streamPath);
    if (hasSound)
    {
        const auto& data = card.data(streamPath);
        const uint32_t start = mtProject.sampleMemory[0].fileDataOffset;
        hasSound = data.size() == start + kFrames * 2;
        for (uint32_t i = 0; hasSound && i < kFrames * 2; i++)
            hasSound = data[start + i] == soundByte(i);
    }
    CHECK_EQ(card.openHandles, 0);
    return { isDone, hasSound };
}
} // namespace

TEST("saving keeps the sound of an instrument that is played from the card")
{
    const Result result = save("Kick", "Kick", false);
    CHECK(result.isDone && result.hasSound);
}

TEST("... also when the sample got another name, or only other capitals")
{
    Result result = save("Kick", "Snare", false);
    CHECK(result.isDone && result.hasSound);
    CHECK(card.exists("Projects/Song/instruments/1 Snare.pti"));
    CHECK(!card.exists("Projects/Song/instruments/1 Kick.pti"));
    result = save("Kick", "kick", false);
    CHECK(result.isDone && result.hasSound);
}

TEST("... also from the file format of older versions")
{
    Result result = save("Kick", "Kick", true);
    CHECK(result.isDone && result.hasSound);
    result = save("Kick", "Snare", true);
    CHECK(result.isDone && result.hasSound);
}

TEST("a card that is full in the middle of saving is an error, and the sound is still there")
{
    const Result result = save("Kick", "Kick", true, 70000);
    CHECK(!result.isDone);
    CHECK(hasError);
    CHECK(result.hasSound);
}
