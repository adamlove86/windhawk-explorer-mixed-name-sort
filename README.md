# Explorer Mixed Name Sort for Windhawk

A narrowly scoped Windhawk mod for Windows 11 File Explorer. It makes files
and folders participate in one continuous natural Name order instead of two
separate blocks.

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

Descending sorting reverses that same continuous sequence.

## Scope and design

- Applies only to filesystem folders handled by Explorer's `CFSFolder` shell
  implementation.
- Changes only Name/default-name comparisons (column zero).
- Uses Explorer display names with `StrCmpLogicalW`, preserving Windows natural
  number sorting.
- Uses in-folder parsing names as a deterministic tie-breaker when hidden file
  extensions make two display names identical.
- Delegates every non-Name column to Explorer's original comparator.
- Does not hook navigation, activation, tabs, shortcuts, or address-bar code.

Keeping other columns native is intentional. Folder values are absent or not
meaningfully comparable for many columns, so forcing them into one ordering can
produce an inconsistent comparator.

## Compatibility

Developed and tested on:

- Windows 11 build 26200, x64
- Windhawk 2.0 alpha 3
- File Explorer Details view

The hook targets an `IShellFolder` vtable method rather than a private symbol,
but internal Explorer implementations can still change between Windows builds.
Virtual folders, search results, archives, libraries, and third-party namespace
extensions are intentionally outside the guaranteed scope.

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

The v0.1.1 implementation was checked with interleaved file/folder names.

| Check | Result |
|---|---|
| Name ascending | Passed: one natural A-Z sequence |
| Name descending | Passed: exact reverse continuous sequence |
| Refresh while Name-sorted | Passed |
| Switch to Date modified | Passed; native folder/file grouping retained |
| Switch to Size | Passed; native behavior retained |
| Switch back to Name | Passed; mixed ordering restored |
| New Explorer tab | Passed; no crash or navigation redirection |
| Desktop shortcut to the fixture | Passed; target remained open and did not redirect to Desktop |
| Ordinary subfolder opening | Passed; target remained open and did not redirect to Desktop |
| C: drive opening | Passed; target remained open and did not redirect to Desktop |
| Explorer process restart | Passed; Windhawk reinjected the mod and mixed Name sorting resumed |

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

The file's `@github` metadata must match the pull-request author. The suggested
first submission should keep the current Name-only scope and document the
filesystem-only limitation. Broader mixed sorting can be considered later only
with column-specific, comparator-safe behavior.

Related background:

- [Windhawk discussion #3138](https://github.com/ramensoftware/windhawk-mods/discussions/3138)
- [Better file sizes in Explorer details](https://github.com/ramensoftware/windhawk-mods/blob/main/mods/explorer-details-better-file-sizes.wh.cpp)

## License

GNU General Public License v3.0. See [LICENSE](LICENSE).
