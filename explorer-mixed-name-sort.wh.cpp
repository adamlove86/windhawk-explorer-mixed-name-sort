// ==WindhawkMod==
// @id              explorer-mixed-name-sort
// @name            Explorer mixed folder and file sorting
// @description     Sorts filesystem folders and files together in one continuous order in Explorer and standard file dialogs
// @version         0.3.0
// @author          Adam Love
// @github          https://github.com/adamlove86
// @homepage        https://github.com/adamlove86/windhawk-explorer-mixed-name-sort
// @include         *
// @exclude         backgroundTaskHost.exe
// @exclude         clang++.exe
// @exclude         consent.exe
// @exclude         conhost.exe
// @exclude         csrss.exe
// @exclude         dwm.exe
// @exclude         fontdrvhost.exe
// @exclude         g++.exe
// @exclude         LockApp.exe
// @exclude         lsass.exe
// @exclude         lld.exe
// @exclude         SearchHost.exe
// @exclude         services.exe
// @exclude         ShellExperienceHost.exe
// @exclude         smss.exe
// @exclude         StartMenuExperienceHost.exe
// @exclude         svchost.exe
// @exclude         windhawk.exe
// @exclude         windhawk-cli.exe
// @exclude         wininit.exe
// @exclude         winlogon.exe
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

The comparison uses each column's typed Shell property value rather than its
formatted text. Name is used as a deterministic tie-breaker. Items which truly
have no value for a column compare as empty values; for example, folders can
only mix meaningfully by Size when another mod supplies folder sizes.

The hook is limited to `CFSFolder::CompareIDs`. It is loaded in ordinary
applications because modern file dialogs run inside the application which opens
them, but excludes critical Windows processes. It does not hook activation,
opening, navigation, tab, shortcut, or address-bar code paths.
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

    PCUITEMID_CHILD childItem = itemId;
    SFGAOF attributes = SFGAO_FOLDER;
    if (FAILED(shellFolder->GetAttributesOf(1, &childItem, &attributes))) {
        return false;
    }

    *isFolder = (attributes & SFGAO_FOLDER) != 0;
    if (hasCacheKey) {
        std::lock_guard<std::mutex> lock(g_cacheMutex);
        if (g_folderTypeCacheFolder == shellFolder) {
            g_folderTypeCache.emplace(std::move(cacheKey), *isFolder);
        }
    }
    return true;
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

    // Explorer's native comparator already has the correct and optimized
    // behavior for two files or two folders. Only replace cross-type
    // comparisons, which are where Explorer imposes its folder/file block.
    bool isFolder1;
    bool isFolder2;
    if (GetIsFolder(shellFolder, itemId1, &isFolder1) &&
        GetIsFolder(shellFolder, itemId2, &isFolder2) &&
        isFolder1 == isFolder2) {
        return original();
    }

    const UINT column = static_cast<UINT>(sortParameter) & SHCIDS_COLUMNMASK;
    int comparison = 0;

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
