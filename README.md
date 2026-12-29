# ClipForge Studio

محرّر فيديو لـ Android، ونسخة سطح مكتب لـ Windows، مكتوب بـ C++17 و Qt 6 / QML.
المستودع ده هو المصدر الرسمي للمشروع، والبناء والاختبارات بيتمّوا على GitHub Actions
لأن جهاز التطوير ما فيهوش Qt ولا Android SDK/NDK ولا مُصرِّف Windows.

## الحالة الحقيقية

| الطبقة | الحالة |
| --- | --- |
| المحرّك (C++17 بدون Qt) | **مبني ومُختبر**: 5 برامج اختبار، 812 فحص، كلها ناجحة على Linux |
| طبقة Qt/QML | **بتُبنى على Windows في CI**، ما اشتغلتش على جهاز حقيقي لحد الآن |
| تطبيق Android (APK) | **بيتبني في CI**، ما اتصبّش على موبايل لحد الآن |
| الميديا، التصدير، الصوت، المؤثرات | **مصمّمة بالكامل، بدون كود** (شوف `docs/architecture.md`) |

القاعدة اللي ماشيين عليها: مفيش وظيفة بتتقال إنها خلصت غير لما يكون فيه بناء ناجح
واختبارات موثّقة. أي حاجة لسه مش مبنية مكتوبة باسمها في `docs/srs.md`.

## الهيكل

```
src/core/          مكدّس الأوامر (Undo/Redo) المشترك
src/timeline/      المخطط الزمني: مسارات، مقاطع، قص، تقسيم، Snapping
src/subtitles/     نموذج الترجمة + SRT + ASS/SSA + عمليات التعديل
src/project/       ملف المشروع .cfs + JSON + الحفظ الآمن + الاسترجاع + Relink
src/ui/            طبقة Qt/QML — واجهة فقط، بلا منطق تحرير
src/media/         (مصمّمة) فك الحاويات وفك التشفير
src/audio/         (مصمّمة) الكسب والـ Fades والخلط
src/effects/       (مصمّمة) المؤثرات والانتقالات
src/render/        (مصمّمة) خطة التصدير ومحرّك الترميز
src/platform/windows/   (مصمّمة) تغليف Windows
src/platform/android/   (مصمّمة) content:// والتخزين والتصدير الطويل
tests/             5 برامج اختبار (812 فحص) بدون أي مكتبة اختبار
tools/             clipforge_cli — المحرّك من سطر الأوامر
docs/              SRS + Architecture + مخطط ملف المشروع
assets/            (فاضي) الأيقونة وخط عربي
```

## البناء والاختبار (بدون Qt)

```
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug -DCLIPFORGE_BUILD_APP=OFF
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

المتطلبات: مُصرِّف C++17 (g++ 11 أو MSVC 2022) و CMake 3.21+. مفيش Qt ولا FFmpeg.

نتيجة ctest على هذا الإصدار:

```
1/5 Test #1: core ........... Passed      (26 فحص)
2/5 Test #2: timeline ....... Passed      (214 فحص)
3/5 Test #3: subtitles ...... Passed      (199 فحص)
4/5 Test #4: project ........ Passed      (90 فحص)
5/5 Test #5: undo ........... Passed      (283 فحص)

100% tests passed, 0 tests failed out of 5
```

## تطبيق سطح المكتب (Windows)

محتاج Qt 6.5+ مع Qt Quick و Qt Quick Controls 2 و Qt Multimedia:

```
cmake -S . -B build -DCMAKE_PREFIX_PATH=C:\Qt\6.8.3\msvc2022_64
cmake --build build --config Debug
```

CMake يبني المحرّك والاختبارات دايماً، ويضيف التطبيق بس لو لقى Qt.

## تطبيق Android (APK)

الطريقة اللي بنستخدمها في CI (شوف `.github/workflows/ci.yml`): تثبيت Qt for Android
عن طريق `aqtinstall`، مع NDK و JDK 17، ثم:

```
cmake -S . -B build-android -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=<Qt>/android_arm64_v8a/lib/cmake/Qt6/qt.toolchain.cmake \
  -DQT_HOST_PATH=<Qt-host> -DCMAKE_BUILD_TYPE=Release
cmake --build build-android
```

الـ APK بيطلع جوه `build-android`، وبيترفع كـ artifact على كل بناء.

## البناء على GitHub Actions

تلات وظايف في `.github/workflows/ci.yml`:

| الوظيفة | بتعمل إيه |
| --- | --- |
| `Linux - engine build and tests` | بتبني المحرّك وتشغّل 812 فحص بدون Qt، وبتفشل لو أي ملف في المحرّك ضمّ هيدر Qt أو FFmpeg |
| `Windows - Qt application (MSVC 2022)` | بتثبّت Qt 6.8.3 بـ aqtinstall، وتبني التطبيق بـ MSVC، وتشغّل اختبارات المحرّك على مُصرِّف تاني |
| `Android - APK (arm64-v8a)` | بتثبّت Qt for Android والـ NDK، وتبني APK |

نتيجة آخر تشغيل مسجّلة في `docs/ci-status.md`، والأخطاء الحقيقية مكتوبة بنصّها.

## الوثائق

- `docs/srs.md` — متطلبات المنتج، وكل متطلب مكتوب جانبه: مبني / بيتصرّف / مصمّم.
- `docs/architecture.md` — التصميم، الطبقات، القرارات، المخاطر، وخطة المراحل.
- `docs/cfs-schema.md` — صيغة ملف المشروع `.cfs` (الإصدار 2) بالتفصيل.

## الحدود الحالية (بصراحة)

- **مفيش تصدير فيديو ولا حرق ترجمة على الفيديو.** المحرّك بيجهّز القرارات، ومفيش
  مُرمِّز في المشروع لسه.
- **مفيش فك تشفير خاص بينا**: معاينة الفيديو ومدة الملف بتيجي من `QMediaPlayer`
  في طبقة Qt، والمحرّك بياخد الأرقام جاهزة.
- **مفيش Waveform ولا Thumbnails ولا مؤثرات ولا انتقالات ولا خلط صوت.**
- **مفيش شريط زمني رسومي**: الواجهة الحالية فيها قائمة مقاطع وسلايدر للمؤشر.
- **التطبيق ما اتجربش على جهاز حقيقي** — لا على Android ولا على Windows.
- **مشروع واحد مفتوح في المرة**، ومفيش مزامنة سحابية، ومفيش شبكة أصلاً.
