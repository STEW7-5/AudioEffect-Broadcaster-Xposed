# VoiceForge X (Pure Zygisk v3.3.0)

محرك تعديل صوت وترددات حيّ ومستقل يعمل بالكامل على طبقة **Zygisk** (بدون أي اعتماد على LSPosed أو Xposed) مع حماية **Zero-Leak** لمنع تسريب الصوت الخام.

## المزايا
- **Zygisk Pure Native + JNI:** اعتراض `android/media/AudioRecord` (JNI) و`AAudio` و`OpenSL ES` مباشرة داخل التطبيقات المستهدفة (مثل Google Meet وWhatsApp وDiscord وTelegram وZoom).
- **مزامنة حيّة بالذاكرة:** صفحة `memfd` مختومة للقراءة فقط (`O_RDONLY` + `F_SEAL_SHRINK | F_SEAL_GROW`) مع `seqlock` للتحديث الفوري أثناء المكالمة بدون إعادة تشغيل التطبيق.
- **تنقية ومعايرة الصوت:** رفع طبيعي ناعم، تخفيف الخشونة والنبحة (`De-Rasp`)، تخفيف الصفير والشخيخ (`De-Esser`)، ومرشح قطع الهسيس عند `9.4kHz`.
- **أمان واستقرار:** قائمة بيضاء لمسارات التطبيقات فقط، محاذاة ELF `16 KB` لأندرويد 15/16، وحماية `Zero-Leak` بكتم تلقائي عند أي خطأ.
- **واجهة عربية منظّمة (RTL):** 3 تبويبات هادئة (`الأصوات` / `الضبط` / `التطبيقات`) مع معاينة حيّة وتحذير السماعة.

## التثبيت
1. ثبّت `app-release.apk` من مخرجات GitHub Actions (`VoiceForge-X-APK`).
2. فلّش `VoiceForge-Zygisk-v3.3.0.zip` في Magisk أو KernelSU (مع ZygiskNext/ReZygisk) وأعد تشغيل الجهاز.
3. لا حاجة لتثبيت أو تفعيل LSPosed إطلاقاً.
