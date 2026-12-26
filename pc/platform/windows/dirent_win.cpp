// Folders for the Windows build (include/dirent.h): read whole at opendir()
// through Windows' wide functions, names in UTF-8, without "." and "..".
#include <windows.h>

#include <dirent.h>
#include <errno.h>
#include <string.h>

#include <string>
#include <vector>

struct ht_dir {
  std::vector<dirent> entries;
  size_t at = 0;
};

namespace {

std::wstring wide(const char* text) {
  const int n = MultiByteToWideChar(CP_UTF8, 0, text, -1, nullptr, 0);
  std::wstring out(n > 0 ? n - 1 : 0, L'\0');
  if (n > 1) MultiByteToWideChar(CP_UTF8, 0, text, -1, out.data(), n);
  return out;
}

}  // namespace

extern "C" {

DIR* ht_opendir(const char* path) {
  if (!path || !*path) { errno = ENOENT; return nullptr; }
  std::wstring pattern = wide(path);
  while (!pattern.empty() && (pattern.back() == L'/' || pattern.back() == L'\\')) pattern.pop_back();
  const DWORD attributes = GetFileAttributesW(pattern.empty() ? L"\\" : pattern.c_str());
  if (attributes == INVALID_FILE_ATTRIBUTES) { errno = ENOENT; return nullptr; }
  if (!(attributes & FILE_ATTRIBUTE_DIRECTORY)) { errno = ENOTDIR; return nullptr; }
  pattern += L"\\*";
  WIN32_FIND_DATAW found;
  HANDLE h = FindFirstFileW(pattern.c_str(), &found);
  DIR* dir = new ht_dir();
  if (h == INVALID_HANDLE_VALUE) return dir;  // empty
  unsigned long number = 1;
  do {
    if (!wcscmp(found.cFileName, L".") || !wcscmp(found.cFileName, L"..")) continue;
    dirent e{};
    e.d_ino = number++;
    e.d_type = (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? DT_DIR : DT_REG;
    if (WideCharToMultiByte(CP_UTF8, 0, found.cFileName, -1, e.d_name, sizeof(e.d_name), nullptr, nullptr) <= 0) continue;
    dir->entries.push_back(e);
  } while (FindNextFileW(h, &found));
  FindClose(h);
  return dir;
}

struct dirent* ht_readdir(DIR* dir) {
  if (!dir || dir->at >= dir->entries.size()) return nullptr;
  return &dir->entries[dir->at++];
}

int ht_closedir(DIR* dir) {
  if (!dir) { errno = EBADF; return -1; }
  delete dir;
  return 0;
}

void ht_rewinddir(DIR* dir) { if (dir) dir->at = 0; }
long ht_telldir(DIR* dir) { return dir ? static_cast<long>(dir->at) : -1; }
void ht_seekdir(DIR* dir, long position) {
  if (dir && position >= 0) dir->at = static_cast<size_t>(position) < dir->entries.size() ? static_cast<size_t>(position) : dir->entries.size();
}

}  // extern "C"
