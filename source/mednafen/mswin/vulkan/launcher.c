// Mednafen - Multi-system Emulator.  GPL-2.0-or-later.
// Optional Windows file picker for the portable Vulkan package.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>
#include <strsafe.h>
#include <wchar.h>

static int error(const wchar_t* text)
{
 MessageBoxW(NULL, text, L"Mednafen Vulkan", MB_ICONERROR | MB_OK);
 return 1;
}

int wmain(int argc, wchar_t** argv)
{
 static wchar_t home[32768], exe[32768], file[32768], command[32768], roms[32768];
 DWORD n = GetModuleFileNameW(NULL, home, ARRAYSIZE(home));
 if(!n || n >= ARRAYSIZE(home) || !wcsrchr(home, L'\\'))
  return error(L"Не удалось определить папку эмулятора.");
 // Keep the trailing backslash so that a drive root also works.
 wcsrchr(home, L'\\')[1] = 0;

 if(argc == 1)
 {
  OPENFILENAMEW ofn = { 0 };
  ofn.lStructSize = sizeof(ofn);
  ofn.lpstrTitle = L"Mednafen Vulkan — выберите игру или образ диска";
  ofn.lpstrFile = file;
  ofn.nMaxFile = ARRAYSIZE(file);
  // Keep BIN tracks out of the default view: disc images need their cue sheet.
  ofn.lpstrFilter = L"Игры и образы дисков\0*.cue;*.ccd;*.toc;*.m3u;*.nes;*.nez;*.unf;*.unif;*.fds;*.sfc;*.smc;*.swc;*.fig;*.bs;*.st;"
                     L"*.gb;*.gbc;*.cgb;*.gba;*.agb;*.md;*.smd;*.sms;*.gg;*.pce;*.sgx;*.ss;*.psx;*.vb;*.vboy;*.lnx;*.ngp;*.ngc;*.ws;*.wsc;"
                     L"*.mai;*.dsk;*.woz;*.po;*.do;*.d13;*.hdv;*.zip;*.zipx;*.gz;*.zst\0"
                     L"Образы компакт-дисков\0*.cue;*.ccd;*.toc;*.m3u\0"
                     L"Картриджи BIN и программы PS-X EXE\0*.bin;*.exe\0"
                     L"Музыкальные файлы\0*.nsf;*.nsfe;*.hes;*.gsf;*.minigsf;*.psf;*.minipsf;*.ssf;*.minissf;*.wsr\0"
                     L"Все файлы\0*.*\0";
  ofn.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_HIDEREADONLY | OFN_DONTADDTORECENT;
  if(SUCCEEDED(StringCchPrintfW(roms, ARRAYSIZE(roms), L"%ls..\\roms", home)))
  {
   DWORD attrs = GetFileAttributesW(roms);
   if(attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY))
    ofn.lpstrInitialDir = roms;
  }
  if(!GetOpenFileNameW(&ofn))
   return CommDlgExtendedError() ? error(L"Не удалось открыть окно выбора игры.") : 0;
 }
 else if(argc == 2)
 {
  n = GetFullPathNameW(argv[1], ARRAYSIZE(file), file, NULL);
  if(!n || n >= ARRAYSIZE(file) || wcschr(file, L'"') || (GetFileAttributesW(file) & FILE_ATTRIBUTE_DIRECTORY))
   return error(L"Проверьте путь к файлу игры.");
 }
 else
  return error(L"Выберите один файл. Для игры на нескольких дисках используйте список M3U.");

 // Only this process and its child use the portable configuration directory.
 if(!SetEnvironmentVariableW(L"MEDNAFEN_HOME", home) ||
    FAILED(StringCchPrintfW(exe, ARRAYSIZE(exe), L"%lsmednafen-vulkan.exe", home)) ||
    FAILED(StringCchPrintfW(command, ARRAYSIZE(command), L"\"%ls\" -force_vulkan \"%ls\"", exe, file)))
  return error(L"Не удалось подготовить запуск. Проверьте длину пути к игре.");

 STARTUPINFOW startup = { 0 };
 PROCESS_INFORMATION process;
 startup.cb = sizeof(startup);
 if(!CreateProcessW(exe, command, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, home, &startup, &process))
  return error(L"Не удалось запустить mednafen-vulkan.exe. Распакуйте архив целиком в папку с правами на запись.");
 CloseHandle(process.hThread);
 CloseHandle(process.hProcess);
 return 0;
}
