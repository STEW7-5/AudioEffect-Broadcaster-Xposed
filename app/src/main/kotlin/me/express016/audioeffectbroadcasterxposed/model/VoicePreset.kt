package me.express016.audioeffectbroadcasterxposed.model

enum class PresetCategory(val titleAr: String) {
    ALL("الكل"),
    NATURAL("طبيعي ومنقّى"),
    CHARACTER("شخصيات"),
    COMMS_SPACE("اتصالات وصدى")
}

enum class VoicePreset(
    val id: Int,
    val nameAr: String,
    val nameEn: String,
    val tag: String,
    val accentHex: Long,
    val shortDesc: String,
    val category: PresetCategory
) {
    NORMAL(0, "طبيعي نقي", "Clean Natural", "CLEAN", 0xFF64D2FF, "صوت واضح مع فلترة خفيفة", PresetCategory.NATURAL),
    SOFT_LIFT(1, "ترفيع ناعم", "Soft Lift", "LIFT", 0xFF00E5FF, "ترفيع بسيط بدون نبحة أو شخيخ", PresetCategory.NATURAL),
    BRIGHT_CLEAN(2, "مشرق وصافي", "Bright Clean", "CRISP", 0xFF38BDF8, "نبرة مرتفعة ناعمة وصافية", PresetCategory.NATURAL),
    FEMALE(3, "أنثوي طبيعي", "Soft Bright", "SOFT", 0xFFFF6B9D, "طبقة أنثوية ناعمة بدون خشونة", PresetCategory.NATURAL),
    BROADCAST(4, "إذاعي فخم", "Podcast Pro", "HOST", 0xFF10E587, "دافئ ومتزن مثل المايك الإذاعي", PresetCategory.NATURAL),
    DEEP(5, "عميق رخيم", "Deep Boss", "LOW", 0xFF5E5CE6, "نبرة عميقة وثقيلة", PresetCategory.NATURAL),

    YOUTHFUL(6, "شبابي لطيف", "Youthful", "LIGHT", 0xFFA78BFA, "ترفيع شبابي خفيف وحيوي", PresetCategory.CHARACTER),
    CHIPMUNK(7, "سنجاب", "Chipmunk", "FUN", 0xFFFFB340, "سريع وحاد ومضحك", PresetCategory.CHARACTER),
    HELIUM(8, "هيليوم", "Helium", "HIGH", 0xFFFF375F, "أعلى طبقة صوت ممكنة", PresetCategory.CHARACTER),
    ROBOT(9, "روبوت", "Robot", "MOD", 0xFF00F5D4, "تعديل حلقي معدني", PresetCategory.CHARACTER),
    DEMON(10, "وحش / ظلام", "Titan", "SUB", 0xFFFF453A, "عمق مع Sub-Octave وصدى", PresetCategory.CHARACTER),
    ALIEN(11, "فضائي", "Alien", "SCI-FI", 0xFFBF5AF2, "كورس وتموج مستقبلي", PresetCategory.CHARACTER),
    WHISPER(12, "همس", "Whisper", "AIR", 0xFF8E8E93, "تحويل النبرة لهمس هوائي", PresetCategory.CHARACTER),

    RADIO(13, "راديو لاسلكي", "Radio", "COMMS", 0xFF32D74B, "نطاق تردد لاسلكي مشبع", PresetCategory.COMMS_SPACE),
    TELEPHONE(14, "هاتف قديم", "Phone", "LO-FI", 0xFF98989D, "فلتر اتصال كلاسيكي", PresetCategory.COMMS_SPACE),
    MEGAPHONE(15, "مكبر صوت", "Megaphone", "LOUD", 0xFFFF9F0A, "صوت ميداني قوي", PresetCategory.COMMS_SPACE),
    CAVE(16, "كهف / صدى", "Cave Echo", "SPACE", 0xFF7D7AFF, "تردد عميق وصدى واسع", PresetCategory.COMMS_SPACE),
    EIGHT_BIT(17, "8-بت", "8-Bit", "RETRO", 0xFF30D158, "تقطيع رقمي كلاسيكي", PresetCategory.COMMS_SPACE),

    CUSTOM(18, "مخصص", "Custom", "MIX", 0xFF00E5FF, "إعداداتك الخاصة", PresetCategory.NATURAL);

    companion object {
        fun fromId(id: Int): VoicePreset = entries.firstOrNull { it.id == id } ?: NORMAL
    }
}
