// ==WindhawkMod==
// @id              explorer-mixed-name-sort
// @name            Explorer mixed folder and file sorting
// @description     Sorts filesystem folders and files together in one continuous order in Explorer and standard file dialogs
// @version         0.4.0
// @author          Adam Love
// @github          https://github.com/adamlove86
// @homepage        https://github.com/adamlove86/windhawk-explorer-mixed-name-sort
// @include         *
// @exclude         AggregatorHost.exe
// @exclude         audiodg.exe
// @exclude         backgroundTaskHost.exe
// @exclude         clang++.exe
// @exclude         cmd.exe
// @exclude         codex-windows-sandbox-service.exe
// @exclude         conhost.exe
// @exclude         consent.exe
// @exclude         ControlServer.exe
// @exclude         crashpad_handler.exe
// @exclude         CrossDeviceResume.exe
// @exclude         CrossDeviceService.exe
// @exclude         csrss.exe
// @exclude         ctfmon.exe
// @exclude         dwm.exe
// @exclude         FileCoAuth.exe
// @exclude         fontdrvhost.exe
// @exclude         g++.exe
// @exclude         GameInputRedistService.exe
// @exclude         GameManagerService3.exe
// @exclude         gamingservices.exe
// @exclude         gamingservicesnet.exe
// @exclude         gsudo.exe
// @exclude         IGCC.exe
// @exclude         IGCCTray.exe
// @exclude         IntelAudioService.exe
// @exclude         IntelCpHDCPSvc.exe
// @exclude         IntelGraphicsSoftware*.exe
// @exclude         ipf_helper.exe
// @exclude         ipf_uf.exe
// @exclude         ipfsvc.exe
// @exclude         jhi_service.exe
// @exclude         lghub_updater.exe
// @exclude         lld.exe
// @exclude         LockApp.exe
// @exclude         lsass.exe
// @exclude         nvcontainer.exe
// @exclude         NVDisplay.Container.exe
// @exclude         NVIDIA Overlay.exe
// @exclude         nvsphelper64.exe
// @exclude         OfficeClickToRun.exe
// @exclude         powershell.exe
// @exclude         PresentMonService.exe
// @exclude         pwsh.exe
// @exclude         pythonw.exe
// @exclude         razer_elevation_service.exe
// @exclude         RazerAppEngine.exe
// @exclude         razerwdl.exe
// @exclude         RtkAudUService64.exe
// @exclude         RzDLLService*.exe
// @exclude         RzEngineMon.exe
// @exclude         SearchHost.exe
// @exclude         SecurityHealthSystray.exe
// @exclude         services.exe
// @exclude         ShellExperienceHost.exe
// @exclude         sihost.exe
// @exclude         smartscreen.exe
// @exclude         smss.exe
// @exclude         SpotifyLauncher.exe
// @exclude         StartMenuExperienceHost.exe
// @exclude         svchost.exe
// @exclude         TabTip.exe
// @exclude         TbtP2pShortcutService.exe
// @exclude         TextInputHost.exe
// @exclude         ThunderboltService.exe
// @exclude         unsecapp.exe
// @exclude         UserOOBEBroker.exe
// @exclude         VSHelper.exe
// @exclude         VSSrv.exe
// @exclude         WidgetBoard.exe
// @exclude         windhawk-cli.exe
// @exclude         windhawk.exe
// @exclude         wininit.exe
// @exclude         winlogon.exe
// @exclude         wlanext.exe
// @exclude         wslservice.exe
// @exclude         WUDFHost.exe
// @exclude         WWAHost.exe
// @exclude         XboxService.exe
// @exclude         XtuService.exe
// @compilerOptions -lshlwapi -lshell32 -lole32 -loleaut32 -lpropsys -luuid
// @license         GPL-3.0
// ==/WindhawkMod==

// Source code is published under the GNU General Public License v3.0.

// ==WindhawkModReadme==
/*
# Explorer mixed folder and file sorting

File Explorer and standard Windows Open/Save dialogs normally partition folders
and files into separate blocks. This mod compares filesystem folders and files
together for every sortable column, so values such as **Name**, **Date
modified**, **Date created**, **Type**, and **Size** form one continuous
ascending or descending order.

Browsable archive files (such as ZIPs) are treated as files, as Explorer itself
treats them, so they sort with the other files instead of bypassing the mixed
comparison. When sorting by **Type**, items of the same type are ordered by
name.

The comparison uses each column's typed Shell property value rather than its
formatted text. Name is used as a deterministic tie-breaker. Items which truly
have no value for a column compare as empty values; for example, folders can
only mix meaningfully by Size when another mod supplies folder sizes.

The hook is limited to `CFSFolder::CompareIDs`. It is loaded in ordinary
applications because modern file dialogs run inside the application which opens
them, but excludes critical Windows processes. It does not hook activation,
opening, navigation, tab, shortcut, or address-bar code paths.

## Excluded programs

Because file dialogs run inside each application, the mod loads into every
program except those excluded. The built-in exclusion list skips critical
Windows processes plus background services and console programs that never show
a file dialog (driver helpers, updaters, game services, shells). That part of
the list was collected from the programs installed on one PC, so it is
incomplete: names for programs you don't have simply do nothing.

To exclude more, open the mod in Windhawk, go to **Advanced**, and add the
program's file name (for example MyService.exe, wildcards like Vendor*.exe
work) to **Custom process exclusion list**. Task Manager's **Details** tab shows
the file name of every running program. Exclusions apply to programs as they
start.
*/
// ==/WindhawkModReadme==

#include <windhawk_utils.h>

#include <atomic>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>

#include <shlobj.h>
#include <shlwapi.h>
#include <propvarutil.h>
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

class StoredPropVariant {
   public:
    explicit StoredPropVariant(const PROPVARIANT& source) {
        PropVariantInit(&value_);
        PropVariantCopy(&value_, &source);
    }

    StoredPropVariant(StoredPropVariant&& other) noexcept {
        std::memcpy(&value_, &other.value_, sizeof(value_));
        PropVariantInit(&other.value_);
    }

    StoredPropVariant& operator=(StoredPropVariant&& other) noexcept {
        if (this != &other) {
            PropVariantClear(&value_);
            std::memcpy(&value_, &other.value_, sizeof(value_));
            PropVariantInit(&other.value_);
        }
        return *this;
    }

    ~StoredPropVariant() { PropVariantClear(&value_); }

    StoredPropVariant(const StoredPropVariant&) = delete;
    StoredPropVariant& operator=(const StoredPropVariant&) = delete;

    HRESULT CopyTo(PROPVARIANT* destination) const {
        return PropVariantCopy(destination, &value_);
    }

   private:
    PROPVARIANT value_;
};

std::mutex g_cacheMutex;

IShellFolder* g_folderTypeCacheFolder;
std::unordered_map<std::string, bool> g_folderTypeCache;

IShellFolder2* g_columnValueCacheFolder;
PROPERTYKEY g_columnValueCacheKey{};
ULONGLONG g_columnValueCacheLastUse;
std::unordered_map<std::string, StoredPropVariant> g_columnValueCache;

bool BuildItemCacheKey(const ITEMIDLIST_RELATIVE* itemId,
                       std::string* cacheKey) {
    UINT itemIdSize = ILGetSize(itemId);
    if (itemIdSize == 0 || itemIdSize > 65536) {
        return false;
    }

    cacheKey->assign(reinterpret_cast<const char*>(itemId), itemIdSize);
    return true;
}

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

bool CompareNames(IShellFolder* shellFolder,
                  const ITEMIDLIST_RELATIVE* itemId1,
                  const ITEMIDLIST_RELATIVE* itemId2,
                  int* comparison) {
    wchar_t displayName1[1024];
    wchar_t displayName2[1024];
    if (!GetItemName(shellFolder, itemId1, SHGDN_NORMAL, displayName1,
                     ARRAYSIZE(displayName1)) ||
        !GetItemName(shellFolder, itemId2, SHGDN_NORMAL, displayName2,
                     ARRAYSIZE(displayName2))) {
        return false;
    }

    *comparison = StrCmpLogicalW(displayName1, displayName2);
    if (*comparison != 0) {
        return true;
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
        *comparison = StrCmpLogicalW(parsingName1, parsingName2);
    }

    return true;
}

bool GetColumnValue(IShellFolder2* shellFolder,
                    const ITEMIDLIST_RELATIVE* itemId,
                    const PROPERTYKEY& propertyKey,
                    PROPVARIANT* value) {
    std::string cacheKey;
    bool hasCacheKey = BuildItemCacheKey(itemId, &cacheKey);
    const ULONGLONG now = GetTickCount64();

    if (hasCacheKey) {
        std::lock_guard<std::mutex> lock(g_cacheMutex);
        if (g_columnValueCacheFolder != shellFolder ||
            !IsEqualPropertyKey(g_columnValueCacheKey, propertyKey) ||
            now - g_columnValueCacheLastUse > 250 ||
            g_columnValueCache.size() > 16384) {
            g_columnValueCacheFolder = shellFolder;
            g_columnValueCacheKey = propertyKey;
            g_columnValueCache.clear();
        }
        g_columnValueCacheLastUse = now;

        if (auto cached = g_columnValueCache.find(cacheKey);
            cached != g_columnValueCache.end()) {
            return SUCCEEDED(cached->second.CopyTo(value));
        }
    }

    VARIANT variant;
    VariantInit(&variant);

    HRESULT result = shellFolder->GetDetailsEx(itemId, &propertyKey, &variant);
    if (SUCCEEDED(result)) {
        result = VariantToPropVariant(&variant, value);
    }

    VariantClear(&variant);

    if (hasCacheKey) {
        std::lock_guard<std::mutex> lock(g_cacheMutex);
        if (g_columnValueCacheFolder == shellFolder &&
            IsEqualPropertyKey(g_columnValueCacheKey, propertyKey)) {
            g_columnValueCache.emplace(std::move(cacheKey),
                                       StoredPropVariant(*value));
        }
    }

    return SUCCEEDED(result);
}

bool GetIsFolder(IShellFolder* shellFolder,
                 const ITEMIDLIST_RELATIVE* itemId,
                 bool* isFolder) {
    std::string cacheKey;
    bool hasCacheKey = BuildItemCacheKey(itemId, &cacheKey);
    if (hasCacheKey) {
        std::lock_guard<std::mutex> lock(g_cacheMutex);
        if (g_folderTypeCacheFolder != shellFolder ||
            g_folderTypeCache.size() > 16384) {
            g_folderTypeCacheFolder = shellFolder;
            g_folderTypeCache.clear();
        }

        if (auto cached = g_folderTypeCache.find(cacheKey);
            cached != g_folderTypeCache.end()) {
            *isFolder = cached->second;
            return true;
        }
    }

    // SFGAO_FOLDER alone also describes browsable archive files (ZIPs, etc.).
    // Native Explorer treats those as files for its file/folder partition,
    // so match that distinction using the actual filesystem attributes.
    wchar_t path[32768];
    DWORD fileAttributes = INVALID_FILE_ATTRIBUTES;
    if (GetItemName(shellFolder, itemId, SHGDN_FORPARSING, path,
                    ARRAYSIZE(path))) {
        fileAttributes = GetFileAttributesW(path);
    }

    if (fileAttributes != INVALID_FILE_ATTRIBUTES) {
        *isFolder = (fileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    } else {
        // Cloud, inaccessible, and other items may not expose an ordinary
        // path. A browsable file can advertise FOLDER and STREAM together.
        PCUITEMID_CHILD childItem = itemId;
        SFGAOF attributes = SFGAO_FOLDER | SFGAO_STREAM;
        if (FAILED(shellFolder->GetAttributesOf(1, &childItem, &attributes))) {
            return false;
        }

        *isFolder = (attributes & SFGAO_FOLDER) != 0 &&
                    (attributes & SFGAO_STREAM) == 0;
    }
    if (hasCacheKey) {
        std::lock_guard<std::mutex> lock(g_cacheMutex);
        if (g_folderTypeCacheFolder == shellFolder) {
            g_folderTypeCache.emplace(std::move(cacheKey), *isFolder);
        }
    }
    return true;
}

// System.ItemTypeText ({B725F130-47EF-101A-A5F1-02608C9EEBAC}, 4): the
// "Type" column. Defined locally to avoid depending on propkey.h linkage.
const PROPERTYKEY kItemTypeTextKey = {
    {0xB725F130, 0x47EF, 0x101A, {0xA5, 0xF1, 0x02, 0x60, 0x8C, 0x9E, 0xEB, 0xAC}},
    4};

bool IsTypeColumn(IShellFolder* shellFolder, UINT column) {
    // CFSFolder's column zero is Name, never Type.
    if (column == 0) {
        return false;
    }

    auto shellFolder2 = reinterpret_cast<IShellFolder2*>(shellFolder);
    PROPERTYKEY propertyKey;
    return SUCCEEDED(shellFolder2->MapColumnToSCID(column, &propertyKey)) &&
           IsEqualPropertyKey(propertyKey, kItemTypeTextKey);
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

    // Canonical comparisons check identity and can include offline locations.
    if (!shellFolder || !itemId1 || !itemId2 ||
        (static_cast<ULONG_PTR>(sortParameter) & SHCIDS_CANONICALONLY)) {
        return original();
    }

    // Explorer's native comparator already has the correct and optimized
    // behavior for two files or two folders. Only replace cross-type
    // comparisons, which are where Explorer imposes its folder/file block.
    //
    // Exception (v0.4.2): the Type column. Native Explorer does not reliably
    // sub-sort items of the same type by name, so Type comparisons always go
    // through the typed-value path below: compare the type text, then fall
    // back to a natural-order Name tie-break.
    const UINT column = static_cast<UINT>(sortParameter) & SHCIDS_COLUMNMASK;
    int comparison = 0;

    bool isFolder1;
    bool isFolder2;
    if (GetIsFolder(shellFolder, itemId1, &isFolder1) &&
        GetIsFolder(shellFolder, itemId2, &isFolder2) &&
        isFolder1 == isFolder2 &&
        !IsTypeColumn(shellFolder, column)) {
        return original();
    }

    // CFSFolder's column zero is its Name column. Keep the known-good display
    // name path for it; current Explorer builds can expose a private name SCID.
    if (column == 0) {
        if (CompareNames(shellFolder, itemId1, itemId2, &comparison) &&
            comparison != 0) {
            return MakeCompareResult(comparison);
        }
        return original();
    }

    // IShellFolder2 extends IShellFolder without changing the inherited
    // interface pointer. CFSFolder implements it for filesystem views.
    auto shellFolder2 = reinterpret_cast<IShellFolder2*>(shellFolder);
    PROPERTYKEY propertyKey;
    if (SUCCEEDED(shellFolder2->MapColumnToSCID(column, &propertyKey))) {
        PROPVARIANT value1;
        PROPVARIANT value2;
        PropVariantInit(&value1);
        PropVariantInit(&value2);

        // A failed lookup is represented as VT_EMPTY. That keeps unsupported
        // or genuinely absent values in the same comparator instead of falling
        // back to Explorer's folder-first ordering.
        GetColumnValue(shellFolder2, itemId1, propertyKey, &value1);
        GetColumnValue(shellFolder2, itemId2, propertyKey, &value2);

        comparison = PropVariantCompareEx(value1, value2, PVCU_DEFAULT,
                                          PVCF_DEFAULT);

        PropVariantClear(&value1);
        PropVariantClear(&value2);

        if (comparison != 0) {
            return MakeCompareResult(comparison);
        }
    }

    // Equal or empty column values use Name as a stable, type-neutral
    // tie-breaker. The original comparator is only needed for identical names.
    if (CompareNames(shellFolder, itemId1, itemId2, &comparison) &&
        comparison != 0) {
        return MakeCompareResult(comparison);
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

    Wh_Log(L"Mixed column sorting vtable hook initialized");
    return TRUE;
}

void Wh_ModUninit() {
    while (g_activeHookCalls.load() != 0) {
        Sleep(10);
    }

    std::lock_guard<std::mutex> lock(g_cacheMutex);
    g_folderTypeCache.clear();
    g_columnValueCache.clear();
}
