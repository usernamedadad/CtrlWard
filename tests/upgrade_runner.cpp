#include "../src/updater.h"
// Integration runner. Keep the installed binaries on a disposable lab profile.
int wmain(int argc, wchar_t** argv) {
    if (argc != 7 || std::wstring(argv[1]) != L"--apply-update") return 2;
    return updater::runApplyUpdate(argc, argv, L"--lab");
}
