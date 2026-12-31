// FCPrimal.exe imports dinput8.dll, so a file with that name next to it gets loaded.
// Every call is passed on to the real one in System32.
#include <windows.h>
#include <string>

static FARPROC real_function(const char* name)
{
    static const HMODULE real = []
    {
        wchar_t folder[MAX_PATH] = {};
        GetSystemDirectoryW(folder, MAX_PATH);  // full path, or we would load ourselves
        return LoadLibraryW((std::wstring(folder) + L"\\dinput8.dll").c_str());
    }();
    return real ? GetProcAddress(real, name) : nullptr;
}

extern "C" HRESULT WINAPI proxy_DirectInput8Create(HINSTANCE program, DWORD version, REFIID iid, void** out, IUnknown* outer)
{
    using Function = HRESULT(WINAPI*)(HINSTANCE, DWORD, REFIID, void**, IUnknown*);
    const auto real = (Function)real_function("DirectInput8Create");
    return real ? real(program, version, iid, out, outer) : E_FAIL;
}

extern "C" HRESULT WINAPI proxy_DllGetClassObject(REFCLSID clsid, REFIID iid, void** out)
{
    using Function = HRESULT(WINAPI*)(REFCLSID, REFIID, void**);
    const auto real = (Function)real_function("DllGetClassObject");
    return real ? real(clsid, iid, out) : E_FAIL;
}

extern "C" HRESULT WINAPI proxy_DllCanUnloadNow() { return S_FALSE; }
