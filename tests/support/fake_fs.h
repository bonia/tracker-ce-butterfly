// SD card in memory. Like FatFs it ignores the case of names, and "/a" is the same as "a".
#pragma once

#include "Platform.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <map>
#include <string>
#include <vector>

class FakeFs : public FileSystem
{
  public:
    struct Entry
    {
        std::string path; // with the case it was created with
        bool isFolder = false;
        std::vector<uint8_t> data;
    };
    struct Handle
    {
        std::string key;
        size_t pos = 0;
        bool isOpen = false;
        bool canWrite = false;
    };

    std::map<std::string, Entry> entries;
    long freeBytes = -1; // -1: no limit
    int openHandles = 0;
    bool isInserted = true;

    // ---- for the tests
    void addFile(const std::string& path, const std::vector<uint8_t>& data)
    {
        addParents(path);
        entries[key(path)] = { trim(path), false, data };
    }
    void addFile(const std::string& path, const std::string& text)
    {
        addFile(path, std::vector<uint8_t>(text.begin(), text.end()));
    }
    void addFolder(const std::string& path)
    {
        addParents(path);
        entries[key(path)] = { trim(path), true, {} };
    }
    std::vector<uint8_t>& data(const std::string& path) { return entries.at(key(path)).data; }
    std::string text(const std::string& path)
    {
        auto it = entries.find(key(path));
        return it == entries.end() ? "<no file>"
                                   : std::string(it->second.data.begin(), it->second.data.end());
    }
    // All paths, for comparing the whole card at once
    std::string listing() const
    {
        std::string out;
        for (const auto& [k, entry] : entries)
            out += (out.empty() ? "" : " ") + entry.path + (entry.isFolder ? "/" : "");
        return out;
    }

    // ---- FileSystem
    bool isSdCardInserted() override { return isInserted; }
    void setMountEventCallback(CardStateChangeCallback) override {}
    bool remount() override { return isInserted; }

    bool exists(const char* path) override
    {
        const std::string k = key(path);
        return k.empty() || entries.count(k) != 0;
    }
    bool rename(const char* oldPath, const char* newPath) override
    {
        const std::string from = key(oldPath), to = key(newPath);
        if (entries.count(from) == 0 || (from != to && entries.count(to) != 0))
            return false;
        std::map<std::string, Entry> moved;
        for (auto it = entries.begin(); it != entries.end();)
        {
            if (it->first == from || it->first.rfind(from + "/", 0) == 0)
            {
                Entry entry = it->second;
                entry.path = trim(newPath) + entry.path.substr(from.size());
                moved[to + it->first.substr(from.size())] = entry;
                it = entries.erase(it);
            }
            else
                ++it;
        }
        entries.insert(moved.begin(), moved.end());
        return true;
    }
    bool mkdir(uint8_t, const char* path, bool) override
    {
        addFolder(path);
        return true;
    }
    bool remove(const char* path) override
    {
        auto it = entries.find(key(path));
        if (it == entries.end() || it->second.isFolder)
            return false;
        entries.erase(it);
        return true;
    }
    bool removeDirWithFiles(const char* path) override
    {
        const std::string k = key(path);
        const bool found = entries.erase(k) != 0;
        eraseBelow(k, false);
        return found;
    }
    bool removeOnlyDirFiles(const char* path) override
    {
        eraseBelow(key(path), true);
        return true;
    }

    size_t getFileSize(const char* path) override
    {
        auto it = entries.find(key(path));
        return it == entries.end() ? 0 : it->second.data.size();
    }
    size_t getFileSize(FileHandle file) override { return entries.at(handle(file).key).data.size(); }
    size_t getFileAvailable(FileHandle file) override
    {
        return getFileSize(file) - std::min(getFileSize(file), handle(file).pos);
    }

    std::tuple<bool, FileHandle> openFile(const char* path,
                                          FileOpenMode mode,
                                          FileHandle* fileHandle) override
    {
        const std::string k = key(path);
        const bool found = entries.count(k) != 0;
        if ((mode == kRead && !found) || (found && entries[k].isFolder))
            return { false, nullptr };
        if (!found)
            addFile(path, std::vector<uint8_t>{});

        Handle* file = fileHandle != nullptr && *fileHandle != nullptr
                         ? static_cast<Handle*>(*fileHandle)
                         : new Handle;
        file->key = k;
        file->pos = mode == kWriteAppend ? entries[k].data.size() : 0;
        file->isOpen = true;
        file->canWrite = mode != kRead;
        openHandles++;
        if (fileHandle != nullptr)
            *fileHandle = file;
        return { true, file };
    }
    int32_t readFile(void* buffer, size_t size, FileHandle file) override
    {
        Handle& h = handle(file);
        const auto& bytes = entries.at(h.key).data;
        const size_t count = h.pos < bytes.size() ? std::min(size, bytes.size() - h.pos) : 0;
        if (count > 0)
            memcpy(buffer, bytes.data() + h.pos, count);
        h.pos += count;
        return static_cast<int32_t>(count);
    }
    int32_t writeFile(const void* source, size_t size, FileHandle file) override
    {
        Handle& h = handle(file);
        if (!h.canWrite)
            return -1;
        auto& bytes = entries.at(h.key).data;
        // Only what makes the file longer takes space; a full card writes a part of the data
        size_t added = h.pos + size > bytes.size() ? h.pos + size - bytes.size() : 0;
        if (freeBytes >= 0 && added > static_cast<size_t>(freeBytes))
        {
            const size_t missing = added - freeBytes;
            size -= std::min(size, missing);
            added = h.pos + size > bytes.size() ? h.pos + size - bytes.size() : 0;
        }
        if (freeBytes >= 0)
            freeBytes -= static_cast<long>(added);
        if (h.pos + size > bytes.size())
            bytes.resize(h.pos + size);
        if (size > 0)
            memcpy(bytes.data() + h.pos, source, size);
        h.pos += size;
        return static_cast<int32_t>(size);
    }
    bool seekFileCur(int offset, FileHandle file) override
    {
        handle(file).pos += offset;
        return true;
    }
    bool seekFile(uint32_t pos, FileHandle file) override
    {
        handle(file).pos = pos;
        return true;
    }
    void closeFile(FileHandle file, bool deleteOnClose) override
    {
        if (file == nullptr)
            return;
        Handle* h = static_cast<Handle*>(file);
        openHandles -= h->isOpen ? 1 : 0;
        h->isOpen = false;
        if (deleteOnClose)
            delete h;
    }
    void endFile(FileHandle) override {}
    bool isFileOpen(FileHandle file) override { return file != nullptr && handle(file).isOpen; }
    bool enableFastSeek(FileHandle, uint32_t*, uint32_t, uint32_t*, uint32_t*) override
    {
        return false;
    }
    bool readSectorsAsync(uint8_t*, uint32_t, uint32_t) override { return false; }
    bool pollAsyncRead(bool*) override { return true; }
    bool waitAsyncRead() override { return true; }
    bool isAsyncReadBusy() override { return false; }

    int createInstrumentsList(const char*, char**, uint8_t, uint32_t*) override { return 0; }
    int countContainedFiles(const char* path) override
    {
        return static_cast<int>(children(path, false).size());
    }
    int createFilesList(const char*, uint8_t, char**, uint8_t, uint16_t, enListFileFilter) override
    {
        return 0;
    }
    void listDirContents(const char* path,
                         DirContentType type,
                         std::function<bool(const char*)> nameFilter,
                         char* names,
                         int namesSize,
                         int maxNameLen,
                         int& count,
                         char** list) override
    {
        int found = 0;
        for (const std::string& name : children(path, type == kFolders))
        {
            const std::string shown = (type == kFolders ? "/" : "") + name;
            const int size = static_cast<int>(shown.size()) + 1;
            if (found >= count || size > namesSize)
                break;
            if (static_cast<int>(name.size()) > maxNameLen || !nameFilter(name.c_str()))
                continue;
            memcpy(names, shown.c_str(), size);
            list[found++] = names;
            names += size;
            namesSize -= size;
        }
        count = found;
    }

    int readNbFiles(const char*) override { return 0; }
    bool nesDir_open(const char* path) override
    {
        dirItems.clear();
        dirPos = 0;
        for (const std::string& name : children(path, true))
            dirItems.push_back({ name, true, 0 });
        for (const std::string& name : children(path, false))
            dirItems.push_back(
              { name, false, static_cast<uint32_t>(getFileSize((trim(path) + "/" + name).c_str())) });
        return exists(path);
    }
    bool nesDir_readItem(char* name, uint8_t* isDir, uint8_t* isHid, uint32_t* size) override
    {
        if (dirPos >= dirItems.size())
            return false;
        const DirItem& item = dirItems[dirPos++];
        strcpy(name, item.name.c_str());
        *isDir = item.isFolder;
        *isHid = 0;
        *size = item.size;
        return true;
    }
    void nesDir_close() override {}

  private:
    struct DirItem
    {
        std::string name;
        bool isFolder;
        uint32_t size;
    };
    std::vector<DirItem> dirItems;
    size_t dirPos = 0;

    static std::string trim(std::string path)
    {
        while (!path.empty() && path.front() == '/')
            path.erase(path.begin());
        while (!path.empty() && path.back() == '/')
            path.pop_back();
        return path;
    }
    static std::string key(const std::string& path)
    {
        std::string k = trim(path);
        for (char& c : k)
            c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
        return k;
    }
    static Handle& handle(FileHandle file)
    {
        assert(file != nullptr && static_cast<Handle*>(file)->isOpen);
        return *static_cast<Handle*>(file);
    }
    void addParents(const std::string& path)
    {
        const std::string t = trim(path);
        for (size_t slash = t.find('/'); slash != std::string::npos; slash = t.find('/', slash + 1))
        {
            const std::string parent = t.substr(0, slash);
            if (entries.count(key(parent)) == 0)
                entries[key(parent)] = { parent, true, {} };
        }
    }
    std::vector<std::string> children(const std::string& path, bool folders) const
    {
        std::vector<std::string> names;
        const std::string prefix = key(path).empty() ? "" : key(path) + "/";
        for (const auto& [k, entry] : entries)
        {
            if (k.rfind(prefix, 0) == 0 && k.find('/', prefix.size()) == std::string::npos &&
                entry.isFolder == folders)
                names.push_back(entry.path.substr(prefix.size()));
        }
        return names;
    }
    void eraseBelow(const std::string& folder, bool filesOnly)
    {
        for (auto it = entries.begin(); it != entries.end();)
        {
            const bool isBelow = it->first.rfind(folder + "/", 0) == 0;
            const bool isDeeper = it->first.find('/', folder.size() + 1) != std::string::npos;
            const bool erase = isBelow && !(filesOnly && (it->second.isFolder || isDeeper));
            it = erase ? entries.erase(it) : std::next(it);
        }
    }
};
