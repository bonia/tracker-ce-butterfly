#include "Recorder.h"
#include "check.h"
#include "fake_platform.h"

#define private public
#include "RecordingSave.h"
#include "fileManager.h"
#undef private
#include "fileManagerDefs.h"

strMtProject mtProject;

namespace
{
uint8_t error;
std::vector<int16_t> left(3000), right(3000);

// Returns the size of the file, or 0 if saving did not even start
size_t save(bool stereo, long freeBytes)
{
    for (size_t i = 0; i < left.size(); i++)
    {
        left[i] = i;
        right[i] = -(int)i;
    }
    card = FakeFs{};
    card.freeBytes = freeBytes;
    newFileManager.setStatus(fmIdle);
    newFileManager.setCurrentOperation(fmNoOperation);
    error = 0;

    FileManagerOperation::init(&card);
    RecordingSave saver;
    char path[] = "Recordings", name[] = "take";
    if (!saver.saveRecordedSound(
          path, name, std::nullopt, left.data(), stereo ? right.data() : left.data(), left.size()))
        return 0;
    for (int i = 0; i < 100 && newFileManager.getCurrentOperation() != fmNoOperation; i++)
        saver.update();
    CHECK_EQ(newFileManager.getCurrentOperation(), fmNoOperation);
    CHECK_EQ(card.openHandles, 0);
    return card.data("Recordings/take.wav").size();
}
uint32_t dataSizeInHeader()
{
    strWavFileHeader header;
    memcpy(&header, card.data("Recordings/take.wav").data(), sizeof(header));
    return header.subchunk2Size;
}
} // namespace

void cFileManager::stopOperationWithError(uint8_t value)
{
    error = value;
    status = value;
    currentOperation = fmNoOperation;
}

TEST("mono and stereo recordings are complete WAV files")
{
    CHECK_EQ(save(false, -1), size_t{ 44 + 6000 });
    CHECK_EQ(newFileManager.getStatus(), fmSaveRecordedSoundEnd);
    CHECK_EQ(dataSizeInHeader(), 6000u);

    CHECK_EQ(save(true, -1), size_t{ 44 + 12000 });
    CHECK_EQ(dataSizeInHeader(), 12000u);
    const int16_t* samples = reinterpret_cast<int16_t*>(card.data("Recordings/take.wav").data() + 44);
    for (int i = 0; i < 3000; i++)
        CHECK(samples[2 * i] == i && samples[2 * i + 1] == -i);
}

TEST("a full card is an error, and what did fit can be opened")
{
    for (bool stereo : { false, true })
    {
        save(stereo, 5000);
        CHECK_EQ(error, fmSaveRecordedError);
        CHECK_EQ(newFileManager.getStatus(), fmSaveRecordedError);
        CHECK(dataSizeInHeader() > 0);
        CHECK(dataSizeInHeader() + 44 <= card.data("Recordings/take.wav").size());
    }
}
