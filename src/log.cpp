#include "common.h"
#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <share.h>

static std::wstring folder_;
static FILE* file_;
static std::string waiting_;
static std::mutex& mutex_ = *new std::mutex;

const std::wstring& output_folder() { return folder_; }

static void try_open()
{
    if (file_ || folder_.empty()) return;
    // "N": Ubisoft Connect restarts the game, and the second copy must not inherit this file.
    // While the first copy still holds it, messages wait in memory.
    // Keep the log of the last game, unless that was only the short first start by Ubisoft Connect.
    WIN32_FILE_ATTRIBUTE_DATA old;
    if (GetFileAttributesExW((folder_ + L"\\dlaa.log").c_str(), GetFileExInfoStandard, &old) && old.nFileSizeLow > 700)
        MoveFileExW((folder_ + L"\\dlaa.log").c_str(), (folder_ + L"\\dlaa_previous.log").c_str(), MOVEFILE_REPLACE_EXISTING);
    file_ = _wfsopen((folder_ + L"\\dlaa.log").c_str(), L"wN", _SH_DENYWR);
    if (file_) { fputs(waiting_.c_str(), file_); waiting_.clear(); }
}

void log_open(const std::wstring& folder)
{
    std::lock_guard lock(mutex_);
    folder_ = folder;
    CreateDirectoryW(folder.c_str(), nullptr);
    try_open();
}

void log_line(const char* format, ...)
{
    char text[1024];
    va_list values;
    va_start(values, format);
    _vsnprintf_s(text, _TRUNCATE, format, values);
    va_end(values);

    std::lock_guard lock(mutex_);
    try_open();
    if (file_) { fprintf(file_, "%s\n", text); fflush(file_); }
    else if (waiting_.size() < 100000) waiting_ += std::string(text) + "\n";
}
