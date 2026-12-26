// HomeTiles.exe: asks which screen size to run and starts that program
// (formats\hometiles-<width>x<height>.exe beside it). Every size is a panel of
// its own with its own settings, like the boards it stands for. Only sizes and
// board names are shown, so nothing here needs a translation. The last size
// chosen is the default the next time (%LOCALAPPDATA%\HomeTiles\last-size).
#include <windows.h>
#include <commctrl.h>

#include <stdio.h>
#include <string>

namespace {

struct Format {
  int width, height;
  const wchar_t* label;
};

// Every board of HomeTiles' device list (docs/index.md) under its screen.
const Format kFormats[] = {
    {1280, 800, L"1280 \u00d7 800\nGuition JC8012P4A1, Waveshare LCD-8, Waveshare LCD-10.1"},
    {1280, 720, L"1280 \u00d7 720\nM5Stack Tab5, Waveshare LCD-5, Waveshare LCD-7 (P4)"},
    {1024, 600, L"1024 \u00d7 600\nGuition JC1060P470C, Guition JC1060F570C, Waveshare 7B, Elecrow CrowPanel 10.1"},
    {800, 480, L"800 \u00d7 480\nWaveshare LCD-4.3 (P4), Waveshare LCD-7 (S3), BIGTREETECH Panda Touch"},
    {720, 720, L"720 \u00d7 720\nWaveshare LCD-4B (P4), Waveshare 86 Panel"},
    {480, 800, L"480 \u00d7 800\nGuition JC4880P443"},
    {480, 480, L"480 \u00d7 480\nGuition ESP32-4848S040, Waveshare LCD-4 (S3), Waveshare LCD-4B (S3), GS-T3E, Panlee ZX3D95CE01S"},
};
constexpr int kFirstId = 100;

std::wstring folder_of_program() {
  wchar_t path[MAX_PATH];
  const DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
  std::wstring dir(path, n);
  const size_t slash = dir.find_last_of(L"\\/");
  return slash == std::wstring::npos ? L"." : dir.substr(0, slash);
}

std::wstring last_size_file() {
  wchar_t base[MAX_PATH];
  const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH);
  if (!n || n >= MAX_PATH) return L"";
  std::wstring dir = std::wstring(base) + L"\\HomeTiles";
  CreateDirectoryW(dir.c_str(), nullptr);
  return dir + L"\\last-size";
}

int read_last() {
  const std::wstring file = last_size_file();
  FILE* f = file.empty() ? nullptr : _wfopen(file.c_str(), L"r");
  if (!f) return 0;
  int w = 0, h = 0;
  const bool ok = fscanf(f, "%dx%d", &w, &h) == 2;
  fclose(f);
  for (int i = 0; ok && i < static_cast<int>(sizeof(kFormats) / sizeof(kFormats[0])); ++i)
    if (kFormats[i].width == w && kFormats[i].height == h) return i;
  return 0;
}

void write_last(const Format& format) {
  const std::wstring file = last_size_file();
  if (FILE* f = file.empty() ? nullptr : _wfopen(file.c_str(), L"w")) {
    fprintf(f, "%dx%d\n", format.width, format.height);
    fclose(f);
  }
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
  constexpr int count = sizeof(kFormats) / sizeof(kFormats[0]);
  TASKDIALOG_BUTTON buttons[count];
  for (int i = 0; i < count; ++i) buttons[i] = {kFirstId + i, kFormats[i].label};
  TASKDIALOGCONFIG config{};
  config.cbSize = sizeof(config);
  config.hInstance = instance;
  config.dwFlags = TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION | TDF_USE_HICON_MAIN;
  config.pszWindowTitle = L"HomeTiles";
  config.pszMainInstruction = L"HomeTiles";
  config.hMainIcon = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(1), IMAGE_ICON, 32, 32, LR_DEFAULTCOLOR));
  config.pButtons = buttons;
  config.cButtons = count;
  config.nDefaultButton = kFirstId + read_last();
  int pressed = 0;
  if (FAILED(TaskDialogIndirect(&config, &pressed, nullptr, nullptr))) return 1;
  const int index = pressed - kFirstId;
  if (index < 0 || index >= count) return 0;
  const Format& format = kFormats[index];
  write_last(format);
  wchar_t name[64];
  swprintf(name, 64, L"\\formats\\hometiles-%dx%d.exe", format.width, format.height);
  const std::wstring program = folder_of_program() + name;
  std::wstring line = L"\"" + program + L"\"";
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  if (!CreateProcessW(program.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
    MessageBeep(MB_ICONERROR);
    return 1;
  }
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return 0;
}
