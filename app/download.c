// Fetches a web address into a file. Loaded only when needed, so the engine stays small.
#include <windows.h>

typedef HRESULT(WINAPI *Fetch)(void *, LPCWSTR, LPCWSTR, DWORD, void *);

int bloodymirror_download(const wchar_t *url, const wchar_t *file) {
    HMODULE lib = LoadLibraryExW(L"urlmon.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    Fetch fetch = lib ? (Fetch)(void *)GetProcAddress(lib, "URLDownloadToFileW") : NULL;
    return fetch && fetch(NULL, url, file, 0, NULL) == S_OK;
}
