# ClipForge Studio

محرّر فيديو لـ Android، ونسخة سطح مكتب لـ Windows، مكتوب بـ C++17 و Qt 6 / QML.
المستودع ده هو المصدر الرسمي للمشروع، والبناء والاختبارات بيتمّوا على GitHub Actions
لأن جهاز التطوير ما فيهوش Qt ولا Android SDK/NDK ولا مُصرِّف Windows.

## الحالة الحقيقية

| الطبقة | الحالة |
| --- | --- |
| المحرّك (C++17 بدون Qt) | **مبني ومُختبر**: 5 برامج اختبار، كلها ناجحة على Linux و MSVC |
| قراءة الميديا (`src/media`) | **مبني ومُشغَّل في CI**: المدة والمقاس ومعدّل الإطارات والترميزات من libavformat |
| التصدير وحرق الترجمة (`src/render`) | **مبني ومُشغَّل في CI على Linux و Windows**: المخطط الزمني كله بيتصدّر مقطع ورا مقطع، الفراغات بتبقى سودة وصامتة، الترجمة بتتحرق بـ libass، والملف MP4 بـ H.264 + AAC. كل قطع بيتفحص على الفريم اللي قبله واللي بعده |
| تطبيق Windows | **بيتبني في CI، والتصدير بيشتغل جواه في CI، وفيه مجلد توزيع فيه الـ DLLs جانب الـ exe**، بس الشباك نفسه ما اتفتحش على جهاز حقيقي |
| تطبيق Android (APK) | **بيتبني وبيتوقّع (signed) في CI**، ومتاح للتنزيل من غير حساب GitHub. الميديا و MediaCodec مربوطين جواه، بس ما اتشغّلش على موبايل لحد الآن |
| مكان الملف المصدَّر (Android) | **مبني ومحزَّم في CI، ما اتشغّلش**: أندرويد مابيدّيش مسار من نافذة الحفظ، بيدّي `content://`، وده FFmpeg مابيفتحهوش. فالملف بيتكتب جوه التطبيق وبعدين بيتنسخ لمجلد **الأفلام/ClipForge** (MediaStore من أندرويد 10، ونسخ مباشر قبل كده)، ورسالة الخلاص بتقول مكانه |
| التصدير وهو في الخلفية (Android) | **مبني ومحزَّم في CI، ما اتشغّلش**: خدمة foreground جوه نفس العملية، بإشعار فيه نسبة التصدير، وبتخلّي التصدير يكمّل لو خرجت من البرنامج أو قفلت الشاشة. الـ CI بيقرا الـ manifest والـ dex من الـ APK ويتأكد إن الخدمة وأذوناتها جواه |
| الصوت (الكسب والـ Fades والخلط) | **مبني ومُشغَّل في CI**: كسب لكل مقطع ولكل مسار، Fade in/out، وخلط كل المسارات في ستيريو واحد. الاختبار بيقيس سعة كل نغمة في الملف المصدَّر |
| المؤثرات والانتقالات | **مصمّمة بدون كود** (`.cfs` schema 2 ملهاش مكان ليهم) |

القاعدة اللي ماشيين عليها: مفيش وظيفة بتتقال إنها خلصت غير لما يكون فيه بناء ناجح
واختبارات موثّقة. أي حاجة لسه مش مبنية مكتوبة باسمها في `docs/srs.md`.

## تنزيل APK

آخر نسخة موقّعة (debug) بتتنشر تلقائياً مع كل بناء ناجح:

```
https://github.com/myfirstarabic/clipforge/releases
```

- المقاس: 30,014,691 بايت (حوالي 28.6 ميجابايت).
- **موقّع بمفتاح debug**، يعني Android هيعرض تحذير "مطوّر غير معروف"، والتطبيق مش
  هيتحدّث بنسخة موقّعة بمفتاح تاني. النسخة اللي للناس محتاجة مفتاح خاص بصاحبه.
- arm64-v8a فقط، و Android 6.0 (API 23) وأحدث. مش هيتثبّت على جهاز 32-bit أو x86.
- **ما اتجربش على موبايل لحد الآن.** أول حاجة في المرحلة الجاية.

## الهيكل

```
src/core/          مكدّس الأوامر (Undo/Redo) المشترك
src/timeline/      المخطط الزمني: مسارات، مقاطع، قص، تقسيم، Snapping
src/subtitles/     نموذج الترجمة + SRT + ASS/SSA + عمليات التعديل
src/project/       ملف المشروع .cfs + JSON + الحفظ الآمن + الاسترجاع + Relink
src/media/         قراءة الملفات: libavformat — المدة، المقاس، الإطارات، الترميزات
src/render/        حرق الترجمة بـ libass + التصدير: فك الترميز، الترميز، الـ MP4
src/ui/            طبقة Qt/QML — واجهة فقط، بلا منطق تحرير
src/audio/         (مصمّمة) الكسب والـ Fades والخلط
src/effects/       (مصمّمة) المؤثرات والانتقالات
src/platform/windows/   (مصمّمة) تغليف Windows: windeployqt + الـ DLLs
src/platform/android/   (مصمّمة) content:// والتخزين والتصدير الطويل
tests/             5 برامج اختبار (812 فحص) بدون أي مكتبة اختبار
tools/             clipforge_cli (المحرّك)، clipforge_export (قراءة وتصدير)،
                   verify_export.py (التحقق من الـ MP4)، android/build-deps.sh
assets/fonts/      DejaVu Sans + Noto Sans Arabic (مترجمين جوه البرنامج)
docs/              SRS + Architecture + مخطط ملف المشروع + حالة CI
```

## البناء والاختبار (بدون Qt)

```
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug -DCLIPFORGE_BUILD_APP=OFF
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

المتطلبات: مُصرِّف C++17 (g++ 11 أو MSVC 2022) و CMake 3.21+. مفيش Qt ولا FFmpeg
مطلوبين للمحرّك؛ طبقة الميديا بتتبني بس لو اتلقى FFmpeg و libass.

نتيجة ctest على هذا الإصدار:

```
1/5 Test #1: core ........... Passed      (26 فحص)
2/5 Test #2: timeline ....... Passed      (214 فحص)
3/5 Test #3: subtitles ...... Passed      (199 فحص)
4/5 Test #4: project ........ Passed      (90 فحص)
5/5 Test #5: undo ........... Passed      (283 فحص)

100% tests passed, 0 tests failed out of 5
```

## التصدير من سطر الأوامر

```
clipforge_export probe clip.mp4
clipforge_export export --input clip.mp4 --in 1000 --out 3000 \
  --output out.mp4 --srt subs.srt --fps 25 --size 640x360 \
  --font-dir assets/fonts
python3 tools/verify_export.py --output out.mp4 --source clip.mp4 \
  --expect-duration 2.0 --width 640 --height 360 --sub-time 1.5 --in-ms 1000
```

وتصدير مخطط زمني كامل من ملف مشروع:

```
clipforge_export timeline --project project.cfs --output out.mp4 --fps 25
python3 tools/timeline_selftest.py --export-tool ./build-media/clipforge_export \
  --workdir work/timeline
```

`--cancel-after-frames N` بيوقف التصدير ويسيب الملف ممسوح — ده اللي CI بيستخدمه
علشان يثبت إن الإلغاء ما بيسيبش ملف نصّه.

## تطبيق سطح المكتب (Windows)

محتاج Qt 6.5+ مع Qt Quick و Qt Quick Controls 2 و Qt Multimedia، وكمان FFmpeg
و libass لو عايز التصدير:

```
cmake -S . -B build -DCMAKE_PREFIX_PATH=C:\Qt\6.8.3\msvc2022_64 `
  -DCLIPFORGE_WINDOWS_DEPS=C:\vcpkg\installed\x64-windows `
  -DCLIPFORGE_WINDOWS_LIBASS=C:\vcpkg\installed\x64-windows
cmake --build build --config Debug
```

CMake يبني المحرّك والاختبارات دايماً، ويضيف التطبيق بس لو لقى Qt، ويضيف طبقة
الميديا بس لو لقى FFmpeg و libass.

## تطبيق Android (APK)

الطريقة اللي بنستخدمها في CI (شوف `.github/workflows/ci.yml`): تثبيت Qt for Android
عن طريق `aqtinstall`، مع NDK و JDK 17، ثم بناء مكتبات الميديا:

```
tools/android/build-deps.sh        # freetype, fribidi, harfbuzz, openh264, libass, FFmpeg
cmake -S . -B build-android -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=<Qt>/android_arm64_v8a/lib/cmake/Qt6/qt.toolchain.cmake \
  -DQT_HOST_PATH=<Qt-host> -DCLIPFORGE_ANDROID_DEPS=<deps-prefix> \
  -DCMAKE_BUILD_TYPE=Release
cmake --build build-android
```

الـ APK اللي بيطلع من `androiddeployqt` بيبقى **غير موقّع** ومش بيتثبّت؛ الـ CI
بيعمل zipalign و يوقّعه بمفتاح debug ويتحقق من التوقيع وينشره.

## التصدير من الواجهة

زر «تصدير المخطط الزمني» في الواجهة بيصدّر المشروع كله بمقاس ومعدّل إطارات
وجودية يختارها المستخدم، أو جزء محدد من المخطط الزمني. القرارات دي بتتاخد في
المحرّك (`planTimelineExport`) والتصدير بينفّذها، فالواجهة وسطر الأوامر بيتفقوا
على معنى «تصدير المخطط الزمني». الواجهة نفسها لسه ما اتشافتش على شاشة.

## البناء على GitHub Actions

أربع وظايف في `.github/workflows/ci.yml`:

| الوظيفة | بتعمل إيه |
| --- | --- |
| `Linux - engine build and tests (no Qt)` | بتبني المحرّك وتشغّل 812 فحص بدون Qt، وبتفشل لو أي ملف في المحرّك ضمّ هيدر Qt أو FFmpeg |
| `Linux - headless export (FFmpeg + libass)` | بتبني FFmpeg LGPL، بتعمل مقطع اختبار، بتصدّره بترجمة محروقة، وبتتحقق من الـ MP4 ومن البكسلات، وبتتأكد إن الإلغاء ما بيسيبش ملف |
| `Windows - Qt application (MSVC 2022)` | بتثبّت Qt 6.8.3 و FFmpeg و libass بـ vcpkg، بتبني التطبيق بـ MSVC، بتشغّل اختبارات المحرّك، وبتصدّر مقطع وتتحقق منه |
| `Android - APK (arm64-v8a)` | بتعمل cross-compile للميديا بـ NDK، بتبني APK، بتتأكد إن مكتبات FFmpeg و libass جواه، وبتوقّعه وتنشره |

نتيجة آخر تشغيل مسجّلة في `docs/ci-status.md`، والأخطاء الحقيقية مكتوبة بنصّها.

## الوثائق

- `docs/srs.md` — متطلبات المنتج، وكل متطلب مكتوب جانبه: مبني / بيشتغل في CI / بيتصرّف / مصمّم.
- `docs/architecture.md` — التصميم، الطبقات، القرارات، المخاطر، وخطة المراحل.
- `docs/cfs-schema.md` — صيغة ملف المشروع `.cfs` (الإصدار 2) بالتفصيل.
- `docs/ci-status.md` — كل وظيفة في CI: بتثبت إيه، وإيه اللي لسه مش مثبت.

## الحدود الحالية (بصراحة)

- **التركيب بقى موجود**: كل مسار فيديو ظاهر بيتصدّر، والمسار اللي بعده في القائمة
  بيغطي اللي قبله، واللي تحته بيبان في الأماكن اللي مفيش فيها مقطع فوقه. مفيش
  دمج (Blend) ولا شفافية لكل مقطع.
- **المُرمِّز على Android**: MediaCodec مربوط عن طريق FFmpeg (`h264_mediacodec`)،
  وبيتجرّب الأول وبيرجع لـ openh264 لو الجهاز رفضه. بس ما اتشغّلش على موبايل،
  فمفيش قياس للسرعة ولا دليل إنه بيشتغل على جهاز حقيقي. على Windows بقى
  Media Foundation (`h264_mf`) هو المُرمِّز اللي بيشتغل فعلاً في CI.
- **مكان الملف على أندرويد ما اتجربش**: الفيديو المفروض يوصل `الأفلام/ClipForge`،
  والترجمة ونسخة المشروع `Documents/ClipForge`، والكود بيعمل كده بطريقتين حسب نسخة
  أندرويد، بس ما اتشغّلش على موبايل. فتح مشروع على أندرويد بينسخ الملف المختار جوه
  التطبيق الأول (لأن اللي راجع من نافذة أندرويد `content://` مش مسار).
- **التصدير في الخلفية**: بقى فيه خدمة foreground بتمنع أندرويد إنه يوقّف التطبيق
  وانت في تطبيق تاني أو الشاشة مقفولة، وبتبعتها إشعار فيه النسبة. **بس لو مسحت
  التطبيق من قائمة التطبيقات (Swipe)، التصدير بيموت**: Qt بينهي التطبيق ساعتها،
  والخدمة في نفس العملية بتموت معاه. الحل الكامل محتاج التصدير يبقى في عملية
  تانية، وده مش مبني. وبرضه **ما اتجربش على موبايل**.
- **الـ APK ما اتثبّتش وما اتشغّلتش على موبايل**، ولا أي ملف تنفيذي Android اتشغّل.
- **تطبيق Windows ما اتفتحش على جهاز**: فيه مجلد توزيع بيتبني في CI (1379 ملف،
  286.7 ميجا) والتصدير بيشتغل منه لوحده، بس الشباك ما اتفتحش. المجلد بقى فيه
  نسخة FFmpeg واحدة بعد ما اتشالت نسخة vcpkg، وأغلب حجمه `opengl32sw.dll`
  و `vc_redist.x64.exe`.
- **مفيش فك تشفير خاص بينا للمعاينة**: المعاينة ومدة الملف بتيجي من `QMediaPlayer`،
  والمحرّك بياخد الأرقام جاهزة. التصدير بيستخدم `src/media` بتاعنا.
- **مفيش Waveform ولا Thumbnails ولا مؤثرات ولا انتقالات.** الخلط الصوتي بقى موجود (كسب + Fades)، بس مفيش Waveform في الواجهة ولا مؤثرات صوتية زي الـ Compressor.
- **الشريط الزمني اتبنى** (صفوف لكل مسار، مقاطع كمستطيلات بأسمائها، مؤشر بيتسحب،
  تحريك وقص من الحواف، تكبير، وعلامات التصدير) — بس **ما اتشافش على شاشة**:
  الكود بيتّراكم في CI، محدش فتحه على موبايل ولا على Windows.
- **مشروع واحد مفتوح في المرة**، ومفيش مزامنة سحابية، ومفيش شبكة أصلاً.
