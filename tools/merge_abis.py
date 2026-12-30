#!/usr/bin/env python3
"""Merges per-ABI APKs into one APK that installs on every phone.

Qt builds one APK per ABI. A phone that is armeabi-v7a only, or an x86_64 emulator,
cannot install an arm64-v8a APK; a universal APK carries all three and Android picks
the right one at install time.

The APKs come from the same source and the same Qt, so everything except lib/<abi>/
is identical: the base APK supplies those entries unchanged, and each extra APK only
contributes its native libraries. The .so entries are written uncompressed because
Android maps them straight out of the APK, and the caller runs zipalign and apksigner
afterwards - the same two steps the single-ABI pipeline already uses.

    python3 tools/merge_abis.py --base arm64.apk --extra v7a.apk x86.apk --out universal.apk
"""
import argparse
import sys
import zipfile


def native_entries(apk):
    with zipfile.ZipFile(apk) as archive:
        return [name for name in archive.namelist() if name.startswith("lib/")]


def merge(base, extras, out):
    with zipfile.ZipFile(base) as base_zip:
        base_entries = base_zip.namelist()
        with zipfile.ZipFile(out, "w") as result:
            for info in base_zip.infolist():
                data = base_zip.read(info.filename)
                # Compression is kept exactly as it was in the source APK. The manifest
                # declares extractNativeLibs="true", so Android unpacks the libraries at
                # install time and storing them uncompressed only makes the download
                # three times bigger.
                result.writestr(zipfile.ZipInfo(info.filename, date_time=info.date_time),
                                data, compress_type=info.compress_type)

            added = {}
            for extra in extras:
                with zipfile.ZipFile(extra) as extra_zip:
                    names = [n for n in extra_zip.namelist() if n.startswith("lib/")]
                    if not names:
                        raise SystemExit(f"{extra}: no lib/ entries, is it an APK?")
                    abis = {n.split("/")[1] for n in names}
                    for name in names:
                        if name in base_entries:
                            # The base already has this ABI; identical input, so skip.
                            continue
                        source_info = extra_zip.getinfo(name)
                        result.writestr(zipfile.ZipInfo(name, date_time=(1980, 1, 1, 0, 0, 0)),
                                        extra_zip.read(name),
                                        compress_type=source_info.compress_type)
                    for abi in abis:
                        added[abi] = sum(1 for n in names if n.split("/")[1] == abi)
    return added


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--base", required=True)
    parser.add_argument("--extra", nargs="+", default=[])
    parser.add_argument("--out", required=True)
    args = parser.parse_args()

    added = merge(args.base, args.extra, args.out)
    with zipfile.ZipFile(args.out) as merged:
        abis = sorted({n.split("/")[1] for n in merged.namelist() if n.startswith("lib/")})
        libs = sum(1 for n in merged.namelist() if n.startswith("lib/"))
    for abi, count in sorted(added.items()):
        print(f"added {count} libraries for {abi}")
    print(f"{args.out}: {len(abis)} ABIs ({', '.join(abis)}), {libs} native libraries")
    if len(abis) < 2:
        print("::error::the merged APK carries only one ABI", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
