// Writes a Start menu shortcut. Windows only offers this through COM, which Blood can't call yet.
#include <windows.h>
#include <shobjidl.h>
#include <shlguid.h>

int bloodymirror_shortcut(const wchar_t *link, const wchar_t *target, const wchar_t *about) {
    IShellLinkW *s = NULL;
    IPersistFile *f = NULL;
    HRESULT init = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    HRESULT r = CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&s);
    if (SUCCEEDED(r)) r = s->lpVtbl->SetPath(s, target);
    if (SUCCEEDED(r)) r = s->lpVtbl->SetDescription(s, about);
    if (SUCCEEDED(r)) r = s->lpVtbl->QueryInterface(s, &IID_IPersistFile, (void **)&f);
    if (SUCCEEDED(r)) r = f->lpVtbl->Save(f, link, TRUE);
    if (f) f->lpVtbl->Release(f);
    if (s) s->lpVtbl->Release(s);
    if (SUCCEEDED(init)) CoUninitialize();
    return SUCCEEDED(r);
}
