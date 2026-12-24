// SPDX-License-Identifier: GPL-3.0-or-later
// The few Win32 file calls that saves, maps and preferences are built on, over
// POSIX. Their logic then stays identical on every system. Include this only
// from a .cpp file, in place of windows.h.
#pragma once
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <string>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __SWITCH__
#include <mutex>
#include <set>
#else
#include <sys/file.h>
#endif

namespace psii::win32 {
struct OpenFile {
    int fd;
#ifdef __SWITCH__
    std::string locked;
#endif
};
using HANDLE=OpenFile*;
inline const HANDLE INVALID_HANDLE_VALUE=nullptr;
constexpr bool TRUE=true;
using DWORD=std::uint32_t;
struct LARGE_INTEGER {long long QuadPart;};
struct BY_HANDLE_FILE_INFORMATION {DWORD dwVolumeSerialNumber,nFileIndexHigh,nFileIndexLow;};
enum : DWORD { GENERIC_READ=1,GENERIC_WRITE=2,FILE_READ_ATTRIBUTES=4 };
enum : DWORD { FILE_SHARE_READ=1,FILE_SHARE_WRITE=2,FILE_SHARE_DELETE=4 };
enum : DWORD { CREATE_NEW=1,OPEN_EXISTING=3,OPEN_ALWAYS=4 };
enum : DWORD { FILE_ATTRIBUTE_NORMAL=0,MOVEFILE_REPLACE_EXISTING=1,MOVEFILE_WRITE_THROUGH=8 };
enum : int { ERROR_FILE_NOT_FOUND=ENOENT,ERROR_FILE_EXISTS=EEXIST,ERROR_SHARING_VIOLATION=EWOULDBLOCK };

inline int GetLastError() {return errno;}
inline DWORD GetCurrentProcessId() {return DWORD(getpid());}
inline std::uint64_t GetTickCount64() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC,&t);
    return std::uint64_t(t.tv_sec)*1000u+std::uint64_t(t.tv_nsec)/1000000u;
}

#ifdef __SWITCH__
// One program runs at a time, so a lock only has to hold within this process.
inline std::mutex locks_mutex;
inline std::set<std::string> locks;
#endif

// A share mode of zero is how the player takes its exclusive profile lock.
inline HANDLE CreateFileW(const char* path,DWORD access,DWORD share,void*,DWORD disposition,DWORD,void*) {
    int flags=(access&GENERIC_WRITE)?((access&GENERIC_READ)?O_RDWR:O_WRONLY):O_RDONLY;
    if(disposition==CREATE_NEW) flags|=O_CREAT|O_EXCL;
    if(disposition==OPEN_ALWAYS) flags|=O_CREAT;
#ifdef O_CLOEXEC
    flags|=O_CLOEXEC;
#endif
    const int fd=::open(path,flags,0666);
    if(fd<0) return INVALID_HANDLE_VALUE;
    auto* file=new OpenFile{fd};
    if(!share) {
#ifdef __SWITCH__
        std::lock_guard guard(locks_mutex);
        if(!locks.insert(path).second) {
            ::close(fd);delete file;errno=EWOULDBLOCK;return INVALID_HANDLE_VALUE;
        }
        file->locked=path;
#else
        if(flock(fd,LOCK_EX|LOCK_NB)) {
            const int reason=errno;
            ::close(fd);delete file;errno=reason;return INVALID_HANDLE_VALUE;
        }
#endif
    }
    return file;
}
inline bool CloseHandle(HANDLE file) {
#ifdef __SWITCH__
    if(!file->locked.empty()) {
        std::lock_guard guard(locks_mutex);
        locks.erase(file->locked);
    }
#endif
    const int result=::close(file->fd);
    delete file;
    return !result;
}
inline bool GetFileSizeEx(HANDLE file,LARGE_INTEGER* size) {
    struct stat info{};
    if(fstat(file->fd,&info)) return false;
    size->QuadPart=info.st_size;
    return true;
}
inline bool ReadFile(HANDLE file,void* data,std::size_t size,DWORD* done,void*) {
    *done=0;
    while(*done<size) {
        const auto n=::read(file->fd,static_cast<char*>(data)+*done,size-*done);
        if(n<0) {if(errno==EINTR) continue;return false;}
        if(!n) break;
        *done+=DWORD(n);
    }
    return true;
}
inline bool WriteFile(HANDLE file,const void* data,std::size_t size,DWORD* done,void*) {
    *done=0;
    while(*done<size) {
        const auto n=::write(file->fd,static_cast<const char*>(data)+*done,size-*done);
        if(n<0) {if(errno==EINTR) continue;return false;}
        if(!n) break;
        *done+=DWORD(n);
    }
    return true;
}
inline bool FlushFileBuffers(HANDLE file) {
    if(!file) {errno=EBADF;return false;}
    return !fsync(file->fd);
}
inline bool DeleteFileW(const char* path) {return !::unlink(path);}
inline bool MoveFileExW(const char* from,const char* to,DWORD) {
#ifdef __SWITCH__
    // The SD card cannot rename over a file. A power cut between these two
    // steps leaves no file under this name. Saves then come back from the
    // backup, which is written first.
    if(::unlink(to) && errno!=ENOENT) return false;
    return !::rename(from,to);
#else
    if(::rename(from,to)) return false;
    // Make the new name durable too.
    std::string folder(to);
    folder.erase(folder.find_last_of('/')+1);
    const int fd=::open(folder.empty()?".":folder.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC);
    if(fd>=0) {fsync(fd);::close(fd);}
    return true;
#endif
}
inline bool CopyFileW(const char* from,const char* to,bool keep_existing) {
    const auto in=CreateFileW(from,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
    if(!in) return false;
    const int out=::open(to,O_WRONLY|O_CREAT|(keep_existing?O_EXCL:O_TRUNC),0666);
    bool ok=out>=0;
    char block[4096];
    DWORD n=1;
    while(ok && n) {
        ok=ReadFile(in,block,sizeof block,&n,nullptr);
        if(ok && n) ok=::write(out,block,n)==ssize_t(n);
    }
    ok=ok && !fsync(out);
    const int reason=errno;
    if(out>=0) ::close(out);
    CloseHandle(in);
    errno=reason;
    return ok;
}
inline bool GetFileInformationByHandle(HANDLE file,BY_HANDLE_FILE_INFORMATION* result) {
#ifdef __SWITCH__
    // The SD card has no file numbers. The contents tell the same story here:
    // whether the save now on the card is the one that was about to be moved.
    std::uint64_t hash=0xcbf29ce484222325u;
    unsigned char block[4096];
    DWORD n=1;
    if(lseek(file->fd,0,SEEK_SET)<0) return false;
    while(n) {
        if(!ReadFile(file,block,sizeof block,&n,nullptr)) return false;
        for(DWORD i=0;i<n;++i) hash=(hash^block[i])*0x100000001b3u;
    }
    *result={1,DWORD(hash>>32),DWORD(hash)};
#else
    struct stat info{};
    if(fstat(file->fd,&info)) return false;
    const auto number=std::uint64_t(info.st_ino);
    *result={DWORD(info.st_dev),DWORD(number>>32),DWORD(number)};
#endif
    return true;
}
}
