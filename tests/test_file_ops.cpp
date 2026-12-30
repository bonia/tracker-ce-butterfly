#include "fileManager/FileOpsWorker.h"

#include "check.h"
#include "fileManager.h"
#include "fake_fs.h"

#include <initializer_list>
#include <memory>

// Names kept inside of instrument and project files are not part of these tests
bool cFileManager::updatePtiInstrumentName(const char*) { return true; }
bool cFileManager::updateProjectFileMetadata(const char*) { return true; }

namespace
{
using Op = FileOpsWorker::OpType;
using State = FileOpsWorker::State;
using Action = FileOpsWorker::CollisionAction;

struct Worker
{
    FakeFs fs;
    std::vector<uint64_t> scratch = std::vector<uint64_t>(sizeof(FileOpsWorker::ScratchLayout) / 8 + 1);
    std::vector<uint8_t> io = std::vector<uint8_t>(FileOpsWorker::kCopyIoBufBytes);
    FileOpsWorker worker;

    bool start(Op op, const char* from, const char* to, std::initializer_list<const char*> names,
               const char* activeProject = "")
    {
        worker.init(&fs, reinterpret_cast<uint8_t*>(scratch.data()), scratch.size() * 8, io.data());
        std::vector<FileOpsWorker::BatchItem> items;
        for (const char* name : names)
        {
            FileOpsWorker::BatchItem item{};
            strcpy(item.name, name);
            const std::string path = std::string(from) + "/" + name;
            item.isFolder = fs.exists(path.c_str()) && fs.entries.at(lower(path)).isFolder;
            items.push_back(item);
        }
        return worker.startBatch(op, from, to, items.data(), items.size(), activeProject);
    }
    static std::string lower(std::string s)
    {
        for (char& c : s)
            c = tolower(c);
        while (!s.empty() && s[0] == '/')
            s.erase(0, 1);
        return s;
    }
    State run()
    {
        int lastPercent = 0;
        for (int i = 0; i < 100000 && worker.getState() == State::kRunning; i++)
        {
            worker.step();
            const int percent = worker.getProgressPercent();
            CHECK(percent >= 0 && percent <= 100);
            lastPercent = percent;
        }
        if (worker.getState() == State::kDone)
            CHECK_EQ(lastPercent, 100);
        return worker.getState();
    }
};
} // namespace

TEST("a folder is copied with everything in it")
{
    Worker w;
    const std::string big(100000, 'b');
    w.fs.addFile("A/one.txt", "1");
    w.fs.addFile("A/Sub/Deep/big.bin", big);
    w.fs.addFolder("A/Empty");
    w.fs.addFolder("B");
    CHECK(w.start(Op::kCopy, "", "B", { "A" }));
    CHECK(w.run() == State::kDone);
    CHECK_STR(w.fs.text("B/A/one.txt"), "1");
    CHECK(w.fs.text("B/A/Sub/Deep/big.bin") == big);
    CHECK(w.fs.exists("B/A/Empty"));
    CHECK(w.fs.text("A/Sub/Deep/big.bin") == big);
    CHECK_EQ(w.fs.openHandles, 0);
}

TEST("move and delete")
{
    Worker w;
    w.fs.addFile("A/x.txt", "x");
    w.fs.addFile("A/F/y.txt", "y");
    w.fs.addFolder("B");
    CHECK(w.start(Op::kMove, "A", "B", { "x.txt", "F" }));
    CHECK(w.run() == State::kDone);
    CHECK_STR(w.fs.listing(), "A/ B/ B/F/ B/F/y.txt B/x.txt");
    CHECK(w.start(Op::kDelete, "B", nullptr, { "F" }));
    CHECK(w.run() == State::kDone);
    CHECK_STR(w.fs.listing(), "A/ B/ B/x.txt");
}

TEST("when the name is taken: overwrite, skip, keep both, cancel")
{
    const struct { Action action; State state; const char* target; const char* second; } cases[] = {
        { Action::kOverwrite, State::kDone, "new", "<no file>" },
        { Action::kSkip, State::kDone, "old", "<no file>" },
        { Action::kAutoRename, State::kDone, "old", "new" },
        { Action::kCancel, State::kCancelled, "old", "<no file>" },
    };
    for (const auto& c : cases)
    {
        Worker w;
        w.fs.addFile("A/x.txt", "new");
        w.fs.addFile("B/x.txt", "old");
        CHECK(w.start(Op::kCopy, "A", "B", { "x.txt" }));
        CHECK(w.run() == State::kWaitCollision);
        CHECK_STR(w.worker.getCollisionTargetName(), "x.txt");
        w.worker.resolveCollision(c.action, false);
        CHECK(w.run() == c.state);
        CHECK_STR(w.fs.text("B/x.txt"), c.target);
        CHECK_STR(w.fs.text("B/x_1.txt"), c.second);
        CHECK_STR(w.fs.text("A/x.txt"), "new");
    }
}

TEST("a full card gives an error and leaves the source")
{
    Worker w;
    w.fs.addFile("A/x.bin", std::string(100000, 'x'));
    w.fs.addFolder("B");
    w.fs.freeBytes = 40000;
    CHECK(w.start(Op::kCopy, "A", "B", { "x.bin" }));
    CHECK(w.run() == State::kError);
    CHECK(w.worker.getErrorMessage()[0] != '\0');
    CHECK_EQ(w.fs.data("A/x.bin").size(), size_t{ 100000 });
    CHECK_EQ(w.fs.openHandles, 0);
}

TEST("a folder is not copied into itself, and system folders are protected")
{
    Worker w;
    w.fs.addFile("A/x.txt", "x");
    w.fs.addFolder("A/B");
    CHECK(w.start(Op::kCopy, "", "A/B", { "A" }));
    CHECK(w.run() == State::kError);
    CHECK_STR(w.fs.listing(), "A/ A/B/ A/x.txt");

    CHECK(FileOpsWorker::isSelfOrDescendant("/A", "a/b"));
    CHECK(FileOpsWorker::isSelfOrDescendant("A", "A/"));
    CHECK(!FileOpsWorker::isSelfOrDescendant("A", "AB"));
    CHECK(FileOpsWorker::isProtectedPath("/System", ""));
    CHECK(FileOpsWorker::isProtectedPath("Projects/Song", "Projects/Song"));
    CHECK(!FileOpsWorker::isProtectedPath("Projects/Song2", "Projects/Song"));
}

TEST("paths")
{
    char out[32];
    FileOpsWorker::normalizePath("//a/b//", out, sizeof(out));
    CHECK_STR(out, "a/b");
    CHECK(FileOpsWorker::joinPath("a/b/", "c", out, sizeof(out)));
    CHECK_STR(out, "a/b/c");
    CHECK(FileOpsWorker::joinPath("", "c", out, sizeof(out)));
    CHECK_STR(out, "c");
    CHECK(!FileOpsWorker::joinPath("a/b", "a name that is too long for it", out, sizeof(out)));
}
