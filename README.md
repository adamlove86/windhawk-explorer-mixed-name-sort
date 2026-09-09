# Explorer Mixed Folder and File Sorting for Windhawk

A Windhawk mod for Windows 11 File Explorer that puts folders and files into
one continuous order instead of two separate blocks. It supports Name and
other comparable Details-view columns, including Date modified and Date
created, in both Explorer and standard Windows Open/Save file dialogs.

For example, ascending Name sorting becomes:

```text
Alpha 1 - folder
Alpha 2 - file.txt
Alpha 3 - folder
Beta 1 - file.txt
Beta 2 - folder
Beta 10 - file.txt
Gamma 2 - file.txt
Gamma 10 - folder
```

Descending sorting reverses that same continuous sequence. Date columns use
the property values supplied by Explorer, so a recently modified folder can
appear directly beside a recently modified file.

## Scope and design

- Applies only to filesystem folders handled by Explorer's `CFSFolder` shell
  implementation.
- Loads in ordinary application processes because a standard file dialog runs
  inside the application that opened it. Critical Windows processes are
  explicitly excluded.
- For same-type pairs (file/file or folder/folder), delegates to Explorer's
  original comparator.
- For file/folder pairs sorted by Name, uses Explorer display names with
  `StrCmpLogicalW`, preserving Windows natural number sorting.
- For other columns, asks `IShellFolder2` for the active column's property key,
  retrieves both typed property values, and compares them with the Windows
  property-system comparator.
- Uses Name as a deterministic tie-breaker when two property values compare
  equally.
- Maintains a bounded, short-lived cache of folder types and typed property
  values during a sort pass to avoid repeatedly querying the shell.
- Does not hook navigation, activation, tabs, shortcuts, or address-bar code.

The mod does not invent missing metadata. If Explorer has no value for a folder
in the selected column, Windows' normal empty-value ordering applies.

## Compatibility

Developed and tested on:

- Windows 11 build 26200, x64
- Windhawk 2.0 alpha 3
- File Explorer Details view

The hook targets an `IShellFolder` vtable method rather than a private symbol,
but internal Explorer implementations can still change between Windows builds.
Virtual folders, search results, archives, libraries, and third-party namespace
extensions are outside the guaranteed scope.

The Size column has an important limitation: Explorer does not calculate native
folder sizes. For meaningful file/folder Size sorting, a separate provider such
as Better file sizes in Explorer details must supply folder-size values. Its
folder-size calculation is optional and is not enabled by this mod.

## Installation

The mod is not yet in Windhawk's official catalog. The tested machine already
has the local build installed as `local@explorer-mixed-name-sort`.

To reproduce a local build:

1. Back up Windhawk data:

   ```powershell
   & 'C:\Program Files\Windhawk\windhawk-cli.exe' data export --out '<backup>.whbackup' --offline --force
   ```

2. Temporarily install the developer tools using the matching official
   Windhawk offline installer:

   ```powershell
   .\windhawk_setup_offline.exe /AUTO_REINSTALL /DEVTOOLS
   ```

3. Install the source from an elevated PowerShell session:

   ```powershell
   & 'C:\Program Files\Windhawk\windhawk-cli.exe' mod install --file '.\explorer-mixed-name-sort.wh.cpp' explorer-mixed-name-sort
   ```

4. Remove the compiler payload afterward by rerunning the same installer
   without `/DEVTOOLS`:

   ```powershell
   .\windhawk_setup_offline.exe /AUTO_REINSTALL
   ```

Once accepted upstream, install it normally from Windhawk's Browse catalog
instead.

## Verification

The v0.3.0 implementation retains the v0.2.0 Explorer checks below and adds
support for standard Windows Open/Save dialogs hosted by application processes.

| Check | Result |
|---|---|
| Name ascending | Passed: one natural A-Z sequence |
| Name descending | Passed: exact reverse continuous sequence |
| Date modified ascending | Passed: exact continuous oldest-to-newest sequence |
| Date modified descending | Passed: exact continuous newest-to-oldest sequence |
| Date created ascending/descending | Passed: folders and files remained interleaved |
| Downloads, 759 items | Passed: folders appeared among files at the correct Date modified positions |
| Standard Open/Save dialog | Covered by loading the same `CFSFolder::CompareIDs` hook in the calling application process |
| Change columns and refresh | Passed; mixed ordering restored consistently |
| New Explorer tab | Passed; no crash or navigation redirection |
| Desktop shortcut to the fixture | Passed; target remained open and did not redirect to Desktop |
| Ordinary subfolder opening | Passed; target remained open and did not redirect to Desktop |
| C: drive opening | Passed; target remained open and did not redirect to Desktop |
| Explorer process restart | Passed; Windhawk reinjected the mod and mixed Name sorting resumed |
| Post-sort CPU check | Passed: Explorer settled to 0.0 CPU seconds over a five-second sample |

The exact published source compiles cleanly for x86 and x64 under Windhawk 2.0
alpha 3. Windhawk's official repository compile helper does not parse the
alpha-suffixed executable version, so this was verified with the alpha 3 CLI's
native local-source compiler instead.

## Rollback

Disable the mod immediately in Windhawk, or from an elevated terminal:

```powershell
& 'C:\Program Files\Windhawk\windhawk-cli.exe' mod disable local@explorer-mixed-name-sort
```

To uninstall it completely:

```powershell
& 'C:\Program Files\Windhawk\windhawk-cli.exe' --yes mod remove local@explorer-mixed-name-sort
```

A pre-install Windhawk backup was also created on the development machine.

## Upstream submission

Windhawk's official collection requires a pull request to
[`ramensoftware/windhawk-mods`](https://github.com/ramensoftware/windhawk-mods)
containing only:

```text
mods/explorer-mixed-name-sort.wh.cpp
```

The file's `@github` metadata must match the pull-request author. Version 0.2.0
is suitable for upstream review as a standalone mod: it is narrowly confined to
filesystem sorting, uses typed property comparison for non-Name columns, and
documents the missing-folder-metadata and namespace limitations. No upstream
pull request or external message has been sent.

Related background:

- [Windhawk discussion #3138](https://github.com/ramensoftware/windhawk-mods/discussions/3138)
- [Better file sizes in Explorer details](https://github.com/ramensoftware/windhawk-mods/blob/main/mods/explorer-details-better-file-sizes.wh.cpp)

## License

GNU General Public License v3.0. See [LICENSE](LICENSE).
