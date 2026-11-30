> [!WARNING]
> **Early alpha.** Expect bugs. Work on copies of anything important, keep
> backups, and start with your playback volume low. The
> [README](https://github.com/Dish-Soap-Apps/DishSoapDaw/blob/v{version}/README.md)
> says what has and has not been tested.

## Download

| Your computer | Download |
| --- | --- |
| Linux, x86_64 (Ubuntu 22.04 or similar, or newer) | `DishSoap-{version}-Linux-x86_64.AppImage` |
| Linux, without FUSE | `DishSoap-{version}-Linux.tar.gz` |
| macOS 11 or newer, Apple silicon or Intel | `DishSoap-{version}-macOS.zip` |
| Windows 10 or 11, 64-bit | `DishSoap-{version}-Windows.zip` |

Each one holds both apps and every bundled plug-in. Except for the AppImage,
**keep everything you unpack together**: Dish Soap finds its plug-ins in the
`VST3` folder beside it.

These downloads are not signed, so macOS and Windows warn about them. Only
continue with a file from this page. `SHA256SUMS.txt` lists each file's
checksum, so you can check that yours arrived intact.

**Linux:** make the AppImage executable and run it:

```sh
chmod +x DishSoap-{version}-Linux-x86_64.AppImage
./DishSoap-{version}-Linux-x86_64.AppImage
```

**macOS:** open the zip, then move the whole `DishSoap-{version}-macOS` folder
to Applications. macOS blocks unsigned apps, and checks each plug-in as well as
the app. To allow this folder, and nothing else, open Terminal and run:

```sh
xattr -dr com.apple.quarantine "/Applications/DishSoap-{version}-macOS"
```

Then open **Dish Soap** in that folder.

**Windows:** right-click the zip, choose **Extract All**, and open
**Dish Soap** in the new folder. If Windows says it protected your PC, choose
**More info**, then **Run anyway**. Sound goes through Windows' own audio system;
ASIO drivers are not supported yet, and neither is agent access.

## Tell us what happens

- **Something is wrong:** choose **Help > Report a bug** in Dish Soap, or use
  the [bug-report form](https://github.com/Dish-Soap-Apps/DishSoapDaw/issues/new?template=bug_report.yml).
- **Something is missing:** use the
  [feature-request form](https://github.com/Dish-Soap-Apps/DishSoapDaw/issues/new?template=feature_request.yml).
- **Anything else:** ask in
  [Discussions](https://github.com/Dish-Soap-Apps/DishSoapDaw/discussions).

`DishSoap-{version}-source.tar.gz` is the complete source code for these
downloads, under the AGPLv3.
