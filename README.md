# VoiceForge X (AudioEffect-Broadcaster-Xposed v3.0.0)

تطوير شامل لمشروع **AudioEffect-Broadcaster-Xposed** ليصبح محرك تعديل صوت وترددات مزدوج الطبقة (**LSPosed Java + Zygisk Native**) يعمل على **الميكروفون نفسه** (مثل Google Meet وWhatsApp وDiscord وZoom) مع حماية **Zero-Leak** لمنع تسريب الصوت الخام، مع الحفاظ الكامل على ميزة بث جلسات `ExoPlayer` و`AudioTrack` الأصلية.

## المزايا الرئيسية
- **هيكلة مزدوجة الطبقات (Dual-Layer):**
  - **LSPosed (Java/Kotlin):** اعتراض جميع نسخ `AudioRecord.read(...)` (`short[]`, `byte[]`, `float[]`, `ByteBuffer`) وحماية `MediaRecorder.start()` + الحفاظ على `ExoPlayer`/`AudioTrack` broadcaster.
  - **Zygisk Native (C++17 / NDK):** اعتراض `libaaudio.so` (`AAudioStream_read` و`AAudioStreamBuilder_setDataCallback`) و`libOpenSLES.so` (مسار تسجيل `AndroidSimpleBufferQueue`) ومكتبات `dlopen` الديناميكية مثل WebRTC داخل **Google Meet**.
- **حماية منع التسريب (Zero-Leak / Fail-Closed):**
  - عند تفعيل وضع الإغلاق الآمن، يتم كتم البافر بالكامل بدلاً من تمرير الصوت الخام في حالة أي خطأ أو صيغة غير مدعومة.
  - زر **كتم طارئ (Hard Mute)** فوري في الواجهة.
- **15 نمط صوت جاهز + معالجة DSP فورية:**
  - طبيعي، عميق، ناعم/أنثوي، سنجاب، روبوت، وحش/ظلام، راديو، هاتف قديم، مكبر صوت، كهف/صدى، فضائي، همس، 8-بت، هيليوم، ومخصص.
  - معادل **5-Band Parametric EQ** (`60Hz`, `250Hz`, `1kHz`, `3.5kHz`, `8kHz`)، **Pitch**، **Formant**، **Ring Mod**، **Echo**، **Chorus**، **Tremolo**، **Drive**، **Bitcrusher**، **Bandpass**، **Whisper**، **Sub-Octave**، و**Noise Gate**.
- **واجهة Obsidian Studio (Jetpack Compose):**
  - مؤشرات حالة حية لطبقات **LSPosed** و**Zygisk** و**Zero-Leak**.
  - **تجربة الصوت مباشرة (Live Mic Preview)** مع موجة صوتية متحركة قبل الدخول للمكالمة.
  - دعم أندرويد **7.0 إلى 16 (API 24–36)** مع محاذاة **16 KB ELF Page Size** الإلزامية لأندرويد 15/16.

## البناء والتثبيت
1. يقوم **GitHub Actions** (`.github/workflows/build.yml`) ببناء:
   - ملف **APK** لموديول LSPosed (`VoiceForge-X-APK`).
   - وحدة **Zygisk** القابلة للتفليش عبر Magisk / KernelSU / APatch (`VoiceForge-Zygisk-v3.0.0.zip`).
2. ثبّت الـ APK وفعّله في **LSPosed** مع تحديد التطبيقات المستهدفة (مثل Google Meet: `com.google.android.apps.tachyon`).
3. فلّش وحدة `VoiceForge-Zygisk-v3.0.0.zip` في **Magisk / KernelSU / APatch** وأعد تشغيل الجهاز لتفعيل هوك AAudio/OpenSL Native.
4. افتح **VoiceForge Studio**، اضغط زر المزامنة واختر صوتك!
