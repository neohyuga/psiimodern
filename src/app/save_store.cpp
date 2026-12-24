// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/save_store.h"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include "platform/posix_files.h"
#include "platform/platform.h"
using namespace psii::win32;
#endif
#include <array>
#include <optional>
#include <system_error>

namespace psii {
namespace fs=std::filesystem;
namespace {
[[noreturn]] void fail(const char* message) {
    throw std::system_error(static_cast<int>(GetLastError()),std::system_category(),message);
}
struct File {
    HANDLE value=INVALID_HANDLE_VALUE;
    File()=default;
    File(const File&)=delete;
    File& operator=(const File&)=delete;
    ~File() { if(value!=INVALID_HANDLE_VALUE) CloseHandle(value); }
    void close() {
        if(!CloseHandle(value)) fail("Close temporary save");
        value=INVALID_HANDLE_VALUE;
    }
};
struct Existing {
    bool exists{};
    std::optional<Image> image;
};
Existing load(const fs::path& name) {
    File f;
    f.value=CreateFileW(name.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
    if(f.value==INVALID_HANDLE_VALUE) {
        if(GetLastError()==ERROR_FILE_NOT_FOUND) return {};
        fail("Open save");
    }
    LARGE_INTEGER size;
    if(!GetFileSizeEx(f.value,&size)) fail("Get save size");
    Image data;
    if(size.QuadPart!=data.size()) return {true,{}};
    DWORD n{};
    if(!ReadFile(f.value,data.data(),data.size(),&n,nullptr) || n!=data.size())
        throw std::runtime_error("Failed to read entire save");
    return {true,data};
}

void preserve(const fs::path& original) {
    for(unsigned id=1;id<=1000;id++) {
        fs::path copy=original;
        copy+=L".damaged-"+std::to_wstring(id);
        if(CopyFileW(original.c_str(),copy.c_str(),TRUE)) return;
        if(GetLastError()!=ERROR_FILE_EXISTS) fail("Preserve damaged save");
    }
    throw std::runtime_error("Cannot preserve damaged save");
}

void publish(const fs::path& target,const Image& bytes,SaveStore::Hook hook,MapStore& maps,bool backup) {
    File f;
    fs::path tmp;
    for(unsigned i=1;i<=1000;i++) {
        tmp=target;
        tmp+=L".tmp-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(i);
        f.value=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(f.value!=INVALID_HANDLE_VALUE) break;
        if(GetLastError()!=ERROR_FILE_EXISTS) fail("Create temporary save");
    }
    if(f.value==INVALID_HANDLE_VALUE) throw std::runtime_error("No unused temporary save name");
    try {
        DWORD written=0;
        // The test hook can interrupt the write between partial chunks.
        constexpr DWORD part=4096;
        for(DWORD at=0;at<bytes.size();at+=part) {
            const bool shorten=at && hook && hook(SaveStore::Stage::Write);
            if(!WriteFile(f.value,bytes.data()+at,part-shorten,&written,nullptr)) fail("Write temporary save");
            if(written!=part) throw std::runtime_error("Short save write");
        }
        const bool unavailable=hook && hook(SaveStore::Stage::Flush);
        if(!FlushFileBuffers(unavailable?INVALID_HANDLE_VALUE:f.value)) fail("Flush temporary save");
        f.close();
        maps.prepare(backup,tmp,bytes);
        if(hook) hook(SaveStore::Stage::Replace);
        if(!MoveFileExW(tmp.c_str(),target.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
            fail("Replace save");
    } catch(...) {
        if(f.value!=INVALID_HANDLE_VALUE) {
            CloseHandle(f.value);
            f.value=INVALID_HANDLE_VALUE;
        }
        DeleteFileW(tmp.c_str());
        throw;
    }
    if(hook) hook(SaveStore::Stage::Published);
    maps.committed(backup,bytes,true);
}
}

struct SaveStore::Handle : File {};
SaveStore::~SaveStore()=default;
fs::path SaveStore::standard() {
#ifndef _WIN32
    return platform::data_directory();
#else
    std::array<wchar_t,32768> path{};
    DWORD count=GetEnvironmentVariableW(L"APPDATA",path.data(),path.size());
    if(!count || count>=path.size() || !fs::path(path.data()).is_absolute())
        throw std::runtime_error("Invalid APPDATA directory");
    return fs::path(path.data())/"PSIIModern"/"shared";
#endif
}

SaveStore::SaveStore(const fs::path& directory)
    :lock(std::make_unique<Handle>()),file(directory/"psii.sav"),backup(directory/"psii.sav.bak") {
    fs::create_directories(directory);
    auto name=directory/"psii.sav.lock";
    lock->value=CreateFileW(name.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_ALWAYS,0,nullptr);
    if(lock->value==INVALID_HANDLE_VALUE) fail("Cannot lock save for exclusive use");
    const Existing main=load(file);
    // An erased primary must not displace a surviving backup on first
    // initialization. A fresh profile still boots with the original fill.
    const bool erased=main.image && (*main.image==blank_save() || *main.image==Image{});
    if(main.image && !erased && repairable(*main.image)) {
        bytes=*main.image;
        maps.open(directory,bytes,false);
        return;
    }
    const auto previous=load(backup);
    if(!previous.exists && (!main.exists || erased)) {
        bytes=main.image.value_or(blank_save());
        maps.open(directory,bytes,false);
        return;
    }
    if(!previous.image || !consistent(*previous.image))
        throw std::runtime_error("Save recovery failed. Existing files have been preserved.");
    bytes=*previous.image;
    if(main.exists) preserve(file);
    maps.open(directory,bytes,true);
    publish(file,bytes,nullptr,maps,false);
    recovered=true;
}

void SaveStore::store(const Image& next,Hook hook) {
    if(!consistent(next)) throw std::runtime_error("Unsafe save boundary");
    if(bytes==next) { maps.committed(false,next,false); return; }
    if(consistent(bytes)) publish(backup,bytes,nullptr,maps,true);
    publish(file,next,hook,maps,false);
    bytes=next;
}
} // namespace psii
