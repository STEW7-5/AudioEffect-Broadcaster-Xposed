package me.express016.audioeffectbroadcasterxposed.model

enum class PresetCategory(val titleAr: String) {
    ALL("الكل"),
    NATURAL("طبيعي"),
    CHARACTER("شخصيات"),
    COMMS_SPACE("مؤثرات")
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
    // Ordered cleanly from calibrated natural female/human voices downward & outward
    FEMALE(3, "أنثوي طبيعي", "Natural Female", "204Hz", 0xFFFF6B9D, "معايَر على صوتك بدون خشونة أو هسيس", PresetCategory.NATURAL),
    BRIGHT_CLEAN(2, "أنثوي دافئ", "Warm Female", "190Hz", 0xFFF472B6, "نبرة هادئة وناعمة مثالية للمكالمات", PresetCategory.NATURAL),
    YOUTHFUL(6, "شبابي خفيف", "Youthful", "167Hz", 0xFFA78BFA, "صوت أصغر وأخف بوضوح طبيعي", PresetCategory.NATURAL),
    SOFT_LIFT(1, "أرفع قليلاً", "Gentle Lift", "140Hz", 0xFF00E5FF, "تفتيح بسيط للنبرة مع تنقية الهسيس", PresetCategory.NATURAL),
    NORMAL(0, "طبيعي نقي", "Clean", "121Hz", 0xFF64D2FF, "صوتك الأصلي مع تصفية الخشونة والضوضاء", PresetCategory.NATURAL),
    BROADCAST(4, "إذاعي دافئ", "Broadcast", "110Hz", 0xFF10E587, "دافئ ومتوازن مثل المايك الإذاعي", PresetCategory.NATURAL),
    DEEP(5, "عميق وهادئ", "Deep", "95Hz", 0xFF5E5CE6, "نبرة رخيمة ومنخفضة", PresetCategory.NATURAL),

    CHIPMUNK(7, "سنجاب", "Chipmunk", "FUN", 0xFFFFB340, "سريع وحاد ومضحك", PresetCategory.CHARACTER),
    HELIUM(8, "هيليوم", "Helium", "HIGH", 0xFFFF375F, "أعلى طبقة صوت ممكنة", PresetCategory.CHARACTER),
    ROBOT(9, "روبوت", "Robot", "MOD", 0xFF00F5D4, "نبرة آلية معدنية", PresetCategory.CHARACTER),
    DEMON(10, "وحش عميق", "Monster", "SUB", 0xFFFF453A, "ضخم ومخيف مع صدى خفيف", PresetCategory.CHARACTER),
    ALIEN(11, "فضائي", "Alien", "SCI-FI", 0xFFBF5AF2, "تموج وامتلاء مستقبلي", PresetCategory.CHARACTER),
    WHISPER(12, "همس", "Whisper", "AIR", 0xFF8E8E93, "تحويل الكلام لهمس ناعم", PresetCategory.CHARACTER),

    RADIO(13, "راديو لاسلكي", "Radio", "COMMS", 0xFF32D74B, "نغمة جهاز اتصال لاسلكي", PresetCategory.COMMS_SPACE),
    TELEPHONE(14, "هاتف قديم", "Phone", "LO-FI", 0xFF98989D, "صوت مكالمة كلاسيكية", PresetCategory.COMMS_SPACE),
    MEGAPHONE(15, "مكبر صوت", "Megaphone", "LOUD", 0xFFFF9F0A, "صوت ميداني قوي وواضح", PresetCategory.COMMS_SPACE),
    CAVE(16, "صدى كهف", "Cave", "ECHO", 0xFF7D7AFF, "صدى واسع وعميق", PresetCategory.COMMS_SPACE),
    EIGHT_BIT(17, "كلاسيكي 8-بت", "8-Bit", "RETRO", 0xFF30D158, "طابع ألعاب قديمة", PresetCategory.COMMS_SPACE),

    CUSTOM(18, "ضبط يدوي", "Custom", "MIX", 0xFF00E5FF, "تعديلاتك المخصصة", PresetCategory.NATURAL);

    companion object {
        fun fromId(id: Int): VoicePreset = entries.firstOrNull { it.id == id } ?: FEMALE
    }
}
