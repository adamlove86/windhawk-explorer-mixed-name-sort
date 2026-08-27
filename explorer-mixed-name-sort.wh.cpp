// ==WindhawkMod==
// @id              explorer-mixed-name-sort
// @name            Explorer mixed folder and file name sorting
// @description     Sorts filesystem folders and files together in one continuous Name order in File Explorer
// @version         0.1.1
// @author          Adam Love
// @github          https://github.com/adamlove86
// @homepage        https://github.com/adamlove86/windhawk-explorer-mixed-name-sort
// @include         explorer.exe
// @compilerOptions -lshlwapi -lshell32 -lole32 -luuid
// @license         GPL-3.0
// ==/WindhawkMod==

// Source code is published under the GNU General Public License v3.0.

// ==WindhawkModReadme==
/*
# Explorer mixed folder and file name sorting

File Explorer normally partitions folders and files into separate blocks. This
mod changes only filesystem **Name** sorting so folders and files form one
continuous natural (A-Z/Z-A) order.

Other columns retain Explorer's normal behavior. Folder values are absent or
incomparable for many columns, so forcing a mixed order there would not define
a stable comparator.

The hook is limited to `CFSFolder::CompareIDs`. It does not hook activation,
opening, navigation, tab, shortcut, or address-bar code paths.
*/
// ==/WindhawkModReadme==

#include <windhawk_utils.h>

#include <atomic>

#include <shlobj.h>
#include <shlwapi.h>
#include <winrt/base.h>

namespace {

std::atomic<unsigned> g_activeHookCalls;

using CompareIDs_t = HRESULT(STDMETHODCALLTYPE*)(
    IShellFolder* shellFolder,
    LPARAM sortParameter,
    const ITEMIDLIST_RELATIVE* itemId1,
    const ITEMIDLIST_RELATIVE* itemId2);
CompareIDs_t CompareIDs_Original;

class HookCallScope {
   public:
    HookCallScope() { ++g_activeHookCalls; }
    ~HookCallScope() { --g_activeHookCalls; }

    HookCallScope(const HookCallScope&) = delete;
    HookCallScope& operator=(const HookCallScope&) = delete;
};

bool GetItemName(IShellFolder* shellFolder,
                 const ITEMIDLIST_RELATIVE* itemId,
                 SHGDNF flags,
                 wchar_t* buffer,
                 UINT bufferLength) {
    STRRET name{};
    if (FAILED(shellFolder->GetDisplayNameOf(itemId, flags, &name))) {
        return false;
    }

    return SUCCEEDED(StrRetToBufW(&name, itemId, buffer, bufferLength));
}

HRESULT MakeCompareResult(int comparison) {
    SHORT result = 0;
    if (comparison < 0) {
        result = -1;
    } else if (comparison > 0) {
        result = 1;
    }

    return MAKE_HRESULT(SEVERITY_SUCCESS, FACILITY_NULL,
                        static_cast<USHORT>(result));
}

HRESULT WINAPI CFSFolder_CompareIDs_Hook(
    IShellFolder* shellFolder,
    LPARAM sortParameter,
    const ITEMIDLIST_RELATIVE* itemId1,
    const ITEMIDLIST_RELATIVE* itemId2) {
    HookCallScope hookCallScope;

    auto original = [&]() {
        return CompareIDs_Original(shellFolder, sortParameter, itemId1, itemId2);
    };

    if (!shellFolder || !itemId1 || !itemId2) {
        return original();
    }

    const UINT column =
        static_cast<UINT>(sortParameter) & SHCIDS_COLUMNMASK;
    // CFSFolder's column zero is its Name column. The shell contract also
    // defines zero as the default name sorting rule. Avoid property lookup here:
    // current Explorer builds can use a private name SCID while exposing the
    // column as System.ItemNameDisplay to UI Automation.
    if (column != 0) {
        return original();
    }

    wchar_t displayName1[1024];
    wchar_t displayName2[1024];
    if (!GetItemName(shellFolder, itemId1, SHGDN_NORMAL, displayName1,
                     ARRAYSIZE(displayName1)) ||
        !GetItemName(shellFolder, itemId2, SHGDN_NORMAL, displayName2,
                     ARRAYSIZE(displayName2))) {
        return original();
    }

    int comparison = StrCmpLogicalW(displayName1, displayName2);
    if (comparison != 0) {
        return MakeCompareResult(comparison);
    }

    // Hidden extensions can make distinct items share a display name. Use
    // in-folder parsing names as a deterministic, type-neutral tie-breaker.
    wchar_t parsingName1[1024];
    wchar_t parsingName2[1024];
    constexpr SHGDNF kParsingNameFlags =
        static_cast<SHGDNF>(SHGDN_FORPARSING | SHGDN_INFOLDER);
    if (GetItemName(shellFolder, itemId1, kParsingNameFlags, parsingName1,
                    ARRAYSIZE(parsingName1)) &&
        GetItemName(shellFolder, itemId2, kParsingNameFlags, parsingName2,
                    ARRAYSIZE(parsingName2))) {
        comparison = StrCmpLogicalW(parsingName1, parsingName2);
        if (comparison != 0) {
            return MakeCompareResult(comparison);
        }
    }

    return original();
}

}  // namespace

BOOL Wh_ModInit() {
    const HRESULT comResult =
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool uninitializeCom = SUCCEEDED(comResult);

    winrt::com_ptr<IShellFolder> desktopFolder;
    if (FAILED(SHGetDesktopFolder(desktopFolder.put())) || !desktopFolder) {
        if (uninitializeCom) {
            CoUninitialize();
        }
        Wh_Log(L"Failed to get the desktop shell folder");
        return FALSE;
    }

    wchar_t windowsPath[MAX_PATH];
    PIDLIST_ABSOLUTE windowsItemId = nullptr;
    winrt::com_ptr<IShellFolder> fileSystemFolder;
    bool folderResolved =
        GetWindowsDirectoryW(windowsPath, ARRAYSIZE(windowsPath)) &&
        SUCCEEDED(SHParseDisplayName(windowsPath, nullptr, &windowsItemId, 0,
                                     nullptr)) &&
        windowsItemId &&
        SUCCEEDED(desktopFolder->BindToObject(
            windowsItemId, nullptr, IID_PPV_ARGS(fileSystemFolder.put()))) &&
        fileSystemFolder;

    if (windowsItemId) {
        ILFree(windowsItemId);
    }
    desktopFolder = nullptr;

    if (!folderResolved) {
        if (uninitializeCom) {
            CoUninitialize();
        }
        Wh_Log(L"Failed to resolve the filesystem folder implementation");
        return FALSE;
    }

    // IShellFolder vtable: IUnknown slots 0-2, ParseDisplayName 3,
    // EnumObjects 4, BindToObject 5, BindToStorage 6, CompareIDs 7.
    constexpr size_t kCompareIDsVtableIndex = 7;
    void** vtable = *reinterpret_cast<void***>(fileSystemFolder.get());
    if (!WindhawkUtils::SetFunctionHook(
            reinterpret_cast<CompareIDs_t>(vtable[kCompareIDsVtableIndex]),
            CFSFolder_CompareIDs_Hook, &CompareIDs_Original)) {
        fileSystemFolder = nullptr;
        if (uninitializeCom) {
            CoUninitialize();
        }
        Wh_Log(L"Failed to hook the CFSFolder IShellFolder::CompareIDs vtable target");
        return FALSE;
    }

    fileSystemFolder = nullptr;
    if (uninitializeCom) {
        CoUninitialize();
    }

    Wh_Log(L"Name sorting vtable hook initialized");
    return TRUE;
}

void Wh_ModUninit() {
    while (g_activeHookCalls.load() != 0) {
        Sleep(10);
    }
}
