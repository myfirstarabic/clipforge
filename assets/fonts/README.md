# Bundled fonts

Android has no fontconfig, so libass cannot find a font by family name there.
These two files are bundled and the app hands their directory to libass
(`ass_set_fonts_dir`), which is why an Arabic subtitle renders on a phone.

| File | Font | Licence |
| --- | --- | --- |
| `NotoSansArabic-Regular.ttf` | Noto Sans Arabic Regular | SIL Open Font License 1.1 |
| `DejaVuSans.ttf` | DejaVu Sans | Bitstream Vera Fonts licence (free, permissive) |

Both licences allow redistribution inside an application. If the project ever
ships a custom Arabic typeface, replace `NotoSansArabic-Regular.ttf` and keep the
licence file next to it.
