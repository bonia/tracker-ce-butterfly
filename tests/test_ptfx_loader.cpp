#include "ptfx_loader.h"

#include "check.h"
#include "fake_platform.h"
#include "mtAudioEngine.h"

#include <functional>
#include <sys/mman.h>

uint8_t externalRamScratchBuff[2 << 20];

alignas(16) static char player[4096];
AudioPlaySdWav* audioEngine::getSdPlayer() { return reinterpret_cast<AudioPlaySdWav*>(player); }
void AudioPlaySdWav::stop() {}

namespace
{
// The loader writes to two registers of the processor. The last address is where the address
// sanitizer looks up the second one.
void addRegisters()
{
    for (uintptr_t address : { 0x4000D000ul, 0xE0082000ul, 0x9C008000ul })
        mmap(reinterpret_cast<void*>(address),
             4096,
             PROT_READ | PROT_WRITE,
             MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED,
             -1,
             0);
}

bool load(std::function<void(PtfxHeader&)> change = nullptr)
{
    static const bool hasRegisters = (addRegisters(), true);
    PtfxHeader header{};
    header.magic = PTFX_MAGIC;
    header.format_version = 1;
    header.code_offset = sizeof(PtfxHeader);
    header.code_size = 100;
    header.bss_size = 50;
    header.init_offset = 0;
    header.set_param_offset = 20;
    header.process_block_offset = 98;
    if (change)
        change(header);

    std::vector<uint8_t> file(sizeof(header) + 100, 7);
    memcpy(file.data(), &header, sizeof(header));
    card.addFile("a.ptfx", file);
    memset(externalRamScratchBuff, 0xEE, sizeof(externalRamScratchBuff));

    PtfxHeader loaded{};
    PtfxInitFunc init;
    PtfxSetParamFunc setParam;
    PtfxProcessBlockFunc process;
    const bool ok = PtfxLoader::loadPlugin("a.ptfx", loaded, init, setParam, process);
    CHECK_EQ(card.openHandles, 0);
    CHECK_EQ(ok, init != nullptr);
    CHECK_EQ(ok, process != nullptr);
    // the memory after the code buffer belongs to others
    CHECK_EQ(externalRamScratchBuff[PtfxLoader::getMaxCodeSize()], 0xEE);
    return ok;
}
} // namespace

TEST("code is loaded and the memory after it is zero")
{
    CHECK(load());
    CHECK_EQ(externalRamScratchBuff[0], 7);
    CHECK_EQ(externalRamScratchBuff[99], 7);
    CHECK_EQ(externalRamScratchBuff[100], 0);
    CHECK_EQ(externalRamScratchBuff[149], 0);
    CHECK_EQ(externalRamScratchBuff[150], 0xEE);
}

TEST("sizes that do not fit are refused, also when their sum wraps around")
{
    const uint32_t max = PtfxLoader::getMaxCodeSize();
    CHECK(load([=](PtfxHeader& h) { h.bss_size = max - 100; }));
    CHECK(!load([=](PtfxHeader& h) { h.bss_size = max - 99; }));
    CHECK(!load([=](PtfxHeader& h) { h.code_size = max + 1; }));
    CHECK(!load([](PtfxHeader& h) { h.bss_size = 0xFFFFFFFF; }));
    CHECK(!load([](PtfxHeader& h) { h.code_size = 0xFFFFFFF0; h.bss_size = 100; }));
}

TEST("entry points outside the code are refused")
{
    CHECK(!load([](PtfxHeader& h) { h.init_offset = 100; }));
    CHECK(!load([](PtfxHeader& h) { h.set_param_offset = 5000; }));
    CHECK(!load([](PtfxHeader& h) { h.process_block_offset = 0x80000000; }));
}

TEST("damaged files are refused")
{
    CHECK(!load([](PtfxHeader& h) { h.magic = 0; }));
    CHECK(!load([](PtfxHeader& h) { h.format_version = 2; }));
    CHECK(!load([](PtfxHeader& h) { h.code_size = 101; })); // more than the file has
}
