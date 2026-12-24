package me.express016.audioeffectbroadcasterxposed.model

enum class VoicePreset(
    val id: Int,
    val nameAr: String,
    val nameEn: String,
    val tag: String,
    val accentHex: Long,
    val shortDesc: String
) {
    NORMAL(0, "طبيعي", "Natural", "CLEAN", 0xFF64D2FF, "صوت واضح بدون تعديل"),
    DEEP(1, "عميق", "Deep Boss", "LOW", 0xFF5E5CE6, "نبرة رخيمة وفخمة"),
    FEMALE(2, "ناعم / أنثوي", "Bright", "HIGH", 0xFFFF6B9D, "طبقة أعلى وأكثر إشراقاً"),
    CHIPMUNK(3, "سنجاب", "Chipmunk", "FUN", 0xFFFFB340, "سريع وحاد ومضحك"),
    ROBOT(4, "روبوت", "Robot", "MOD", 0xFF00F5D4, "تعديل حلقي معدني"),
    DEMON(5, "وحش / ظلام", "Titan", "SUB", 0xFFFF453A, "عمق مع Sub-Octave وصدى"),
    RADIO(6, "راديو", "Radio", "COMMS", 0xFF32D74B, "نطاق تردد لاسلكي مشبع"),
    TELEPHONE(7, "هاتف قديم", "Phone", "LO-FI", 0xFF98989D, "فلتر اتصال كلاسيكي"),
    MEGAPHONE(8, "مكبر صوت", "Megaphone", "LOUD", 0xFFFF9F0A, "صوت ميداني قوي"),
    CAVE(9, "كهف / صدى", "Cave Echo", "SPACE", 0xFF7D7AFF, "تردد عميق وصدى واسع"),
    ALIEN(10, "فضائي", "Alien", "SCI-FI", 0xFFBF5AF2, "كورس وتموج مستقبلي"),
    WHISPER(11, "همس", "Whisper", "AIR", 0xFF8E8E93, "تحويل النبرة لهمس هوائي"),
    EIGHT_BIT(12, "8-بت", "8-Bit", "RETRO", 0xFF30D158, "تقطيع رقمي كلاسيكي"),
    HELIUM(13, "هيليوم", "Helium", "EXTREME", 0xFFFF375F, "أعلى طبقة صوت ممكنة"),
    CUSTOM(14, "مخصص", "Custom", "MIX", 0xFF00E5FF, "إعداداتك الخاصة");

    companion object {
        fun fromId(id: Int): VoicePreset = entries.firstOrNull { it.id == id } ?: NORMAL
    }
}
