/* Shaping (text.c includes this file): text whose letters change with their neighbours, are not drawn in the
 * order they are written, or run right to left. Nothing is shipped and no library is used; the rules are the
 * font's own (OpenType layout) and Unicode's.
 *
 *   fallback   a font's chain (font_fallback): a letter the font lacks comes from the next font that has it
 *   bidi       Arabic and Hebrew run right to left, numbers and Latin names inside them left to right: Unicode's
 *              bidirectional algorithm, its everyday part (no explicit embeddings or isolates); brackets mirrored
 *   GSUB       every kind of substitution: single, multiple, alternate, ligature, contextual, chained contextual,
 *              reverse chained; each lookup's flags (ignore bases, ligatures, marks; mark attachment classes and
 *              mark filtering sets) and GDEF's glyph classes
 *   GPOS       single and pair adjustments, cursive attachment, marks on bases, on ligatures and on marks,
 *              contextual and chained positioning
 *   shapers    Arabic script (each letter's form from its neighbours: isol, fina, medi, init), the Indic scripts
 *              (Devanagari, Bengali, Gurmukhi, Gujarati, Oriya, Tamil, Telugu, Kannada, Malayalam, Sinhala:
 *              syllables, the base consonant, reph, half and below-base forms, the matras that are written after
 *              their consonant but drawn before it, split matras), Khmer (coeng, the pre-base vowels and ro),
 *              Myanmar (kinzi, medial ra and the e vowel before the consonant), Thai and Lao (sara am); every
 *              other script in the plain way (ccmp, locl, liga, calt; kern, mark, mkmk)
 * Done the way HarfBuzz does it (its published algorithms; none of its code), so a font made for that works here.
 * What a string came out as is kept: the strings of a frame are drawn again in the next one. */

#define SH_CAP 1024                                  /* letters a string is shaped with, at most */

enum { SC_COMMON, SC_INHERITED, SC_LATIN, SC_GREEK, SC_CYRILLIC, SC_ARMENIAN, SC_HEBREW, SC_ARABIC, SC_DEVA, SC_BENG,
       SC_GURU, SC_GUJR, SC_ORYA, SC_TAML, SC_TELU, SC_KNDA, SC_MLYM, SC_SINH, SC_THAI, SC_LAO, SC_MYMR, SC_GEOR,
       SC_ETHI, SC_KHMR, SC_HANGUL, SC_KANA, SC_HAN, SC_OTHER };
#define SC_INDIC(s) ((s) >= SC_DEVA && (s) <= SC_SINH)

static int sh_script(u32 c) {
    if (c < 0x80) return (c | 32) >= 'a' && (c | 32) <= 'z' ? SC_LATIN : SC_COMMON;
    if (c >= 0x300 && c <= 0x36F) return SC_INHERITED;
    if (c == 0x200C || c == 0x200D || (c >= 0xFE00 && c <= 0xFE0F)) return SC_INHERITED;
    if ((c >= 0xC0 && c <= 0x24F && c != 0xD7 && c != 0xF7) || (c >= 0x1E00 && c <= 0x1EFF) || (c >= 0x2C60 && c <= 0x2C7F) ||
        (c >= 0xA720 && c <= 0xA7FF) || (c >= 0x250 && c <= 0x2AF)) return SC_LATIN;
    if ((c >= 0x370 && c <= 0x3FF) || (c >= 0x1F00 && c <= 0x1FFF)) return SC_GREEK;
    if ((c >= 0x400 && c <= 0x52F) || (c >= 0x1C80 && c <= 0x1C8F) || (c >= 0x2DE0 && c <= 0x2DFF) || (c >= 0xA640 && c <= 0xA69F)) return SC_CYRILLIC;
    if ((c >= 0x530 && c <= 0x58F) || (c >= 0xFB13 && c <= 0xFB17)) return SC_ARMENIAN;
    if ((c >= 0x590 && c <= 0x5FF) || (c >= 0xFB1D && c <= 0xFB4F)) return SC_HEBREW;
    if ((c >= 0x600 && c <= 0x6FF) || (c >= 0x750 && c <= 0x77F) || (c >= 0x870 && c <= 0x8FF) || (c >= 0xFB50 && c <= 0xFDFF) ||
        (c >= 0xFE70 && c <= 0xFEFF)) return SC_ARABIC;
    if ((c >= 0x900 && c <= 0x97F) || (c >= 0xA8E0 && c <= 0xA8FF)) return c == 0x964 || c == 0x965 ? SC_COMMON : SC_DEVA;
    if (c >= 0x980 && c <= 0x9FF) return SC_BENG;
    if (c >= 0xA00 && c <= 0xA7F) return SC_GURU;
    if (c >= 0xA80 && c <= 0xAFF) return SC_GUJR;
    if (c >= 0xB00 && c <= 0xB7F) return SC_ORYA;
    if (c >= 0xB80 && c <= 0xBFF) return SC_TAML;
    if (c >= 0xC00 && c <= 0xC7F) return SC_TELU;
    if (c >= 0xC80 && c <= 0xCFF) return SC_KNDA;
    if (c >= 0xD00 && c <= 0xD7F) return SC_MLYM;
    if (c >= 0xD80 && c <= 0xDFF) return SC_SINH;
    if (c >= 0xE00 && c <= 0xE7F) return SC_THAI;
    if (c >= 0xE80 && c <= 0xEFF) return SC_LAO;
    if ((c >= 0x1000 && c <= 0x109F) || (c >= 0xA9E0 && c <= 0xA9FF) || (c >= 0xAA60 && c <= 0xAA7F)) return SC_MYMR;
    if ((c >= 0x10A0 && c <= 0x10FF) || (c >= 0x1C90 && c <= 0x1CBF) || (c >= 0x2D00 && c <= 0x2D2F)) return SC_GEOR;
    if ((c >= 0x1100 && c <= 0x11FF) || (c >= 0x3130 && c <= 0x318F) || (c >= 0xAC00 && c <= 0xD7AF)) return SC_HANGUL;
    if ((c >= 0x1200 && c <= 0x139F) || (c >= 0x2D80 && c <= 0x2DDF) || (c >= 0xAB00 && c <= 0xAB2F)) return SC_ETHI;
    if ((c >= 0x1780 && c <= 0x17FF) || (c >= 0x19E0 && c <= 0x19FF)) return SC_KHMR;
    if ((c >= 0x3040 && c <= 0x30FF) || (c >= 0x31F0 && c <= 0x31FF)) return SC_KANA;
    if ((c >= 0x2E80 && c <= 0x2FDF) || (c >= 0x3400 && c <= 0x4DBF) || (c >= 0x4E00 && c <= 0x9FFF) || (c >= 0xF900 && c <= 0xFAFF) ||
        (c >= 0x20000 && c <= 0x3FFFF)) return SC_HAN;
    if (c >= 0x2000 && c <= 0x2BFF) return SC_COMMON;              /* punctuation, symbols, arrows */
    if ((c >= 0x3000 && c <= 0x303F) || (c >= 0xFF00 && c <= 0xFFEF)) return SC_COMMON;
    if (c >= 0xA0 && c <= 0xBF) return SC_COMMON;
    if (c == 0xD7 || c == 0xF7) return SC_COMMON;
    return SC_OTHER;
}

/* the scripts that need more than one glyph after another (or run right to left) */
static int sh_complex(u32 c) {
    return (c >= 0x590 && c <= 0x8FF) || (c >= 0x900 && c <= 0xDFF) || (c >= 0xE00 && c <= 0xEFF) || (c >= 0x1000 && c <= 0x109F) ||
           (c >= 0x1780 && c <= 0x17FF) || (c >= 0xFB1D && c <= 0xFDFF) || (c >= 0xFE70 && c <= 0xFEFF) || c == 0x200F || c == 0x200E;
}

static int sh_ignorable(u32 c) {                     /* drawn as nothing: joiners, marks of direction, soft hyphen... */
    return c == 0xAD || (c >= 0x200B && c <= 0x200F) || (c >= 0x202A && c <= 0x202E) || (c >= 0x2060 && c <= 0x2064) ||
           c == 0xFEFF || (c >= 0xFE00 && c <= 0xFE0F) || c == 0x34F;
}

/* ---------------------------------------------------------------- the bidirectional algorithm, its common part */
enum { BD_L, BD_R, BD_AL, BD_EN, BD_AN, BD_ES, BD_ET, BD_CS, BD_NSM, BD_WS, BD_ON, BD_BN };

static int sh_is_mark(u32 c);

static u8 sh_bidi(u32 c) {
    if (c >= '0' && c <= '9') return BD_EN;
    if (c == '+' || c == '-' || c == 0x2212) return BD_ES;
    if (c == '#' || c == '$' || c == '%' || c == 0xB0 || c == 0xA2 || c == 0xA3 || c == 0xA5 || (c >= 0x20A0 && c <= 0x20CF) ||
        c == 0x2030 || c == 0x2032 || c == 0x2033) return BD_ET;
    if (c == ',' || c == '.' || c == ':' || c == '/' || c == 0xA0 || c == 0x60C || c == 0x202F) return BD_CS;
    if (c == ' ' || c == '\t' || c == 0x2007 || c == 0x2009 || c == 0x3000 || (c >= 0x2000 && c <= 0x200A)) return BD_WS;
    if (c == 0x200C || c == 0x200D || c == 0xAD || c == 0xFEFF || (c >= 0x2060 && c <= 0x2064)) return BD_BN;
    if (c == 0x200E) return BD_L;
    if (c == 0x200F) return BD_R;
    if (c < 0x80) return ((c | 32) >= 'a' && (c | 32) <= 'z') ? BD_L : BD_ON;
    if ((c >= 0x590 && c <= 0x5FF) || (c >= 0xFB1D && c <= 0xFB4F)) return (c >= 0x591 && c <= 0x5C7 && c != 0x5BE && c != 0x5C0 && c != 0x5C3 && c != 0x5C6) ? BD_NSM : BD_R;
    if ((c >= 0x600 && c <= 0x6FF) || (c >= 0x750 && c <= 0x77F) || (c >= 0x870 && c <= 0x8FF) || (c >= 0xFB50 && c <= 0xFDFF) || (c >= 0xFE70 && c <= 0xFEFF)) {
        if ((c >= 0x660 && c <= 0x669) || c == 0x66B || c == 0x66C || (c >= 0x600 && c <= 0x605) || c == 0x6DD) return BD_AN;
        if (c >= 0x6F0 && c <= 0x6F9) return BD_EN;
        if (c == 0x66A) return BD_ET;
        if (sh_is_mark(c)) return BD_NSM;
        return BD_AL;
    }
    if (sh_is_mark(c)) return BD_NSM;
    if ((c >= 0x2010 && c <= 0x2027) || (c >= 0x2030 && c <= 0x205E) || (c >= 0xA1 && c <= 0xBF) || c == 0xD7 || c == 0xF7 ||
        (c >= 0x2190 && c <= 0x2BFF) || (c >= 0x3001 && c <= 0x3003) || (c >= 0x3008 && c <= 0x3011) || (c >= 0xFE50 && c <= 0xFE6F))
        return BD_ON;
    return BD_L;
}

static u32 sh_mirror(u32 c) {
    switch (c) {
    case '(': return ')'; case ')': return '('; case '[': return ']'; case ']': return '[';
    case '{': return '}'; case '}': return '{'; case '<': return '>'; case '>': return '<';
    case 0xAB: return 0xBB; case 0xBB: return 0xAB; case 0x2039: return 0x203A; case 0x203A: return 0x2039;
    case 0x2264: return 0x2265; case 0x2265: return 0x2264;
    }
    return c;
}

/* levels: 0 or 2 left to right, 1 right to left; base: the paragraph's (0 or 1) */
static void sh_bidi_levels(const u32 *cp, int n, int base, u8 *lv) {
    static u8 t[SH_CAP];
    for (int i = 0; i < n; i++) t[i] = sh_bidi(cp[i]);
    u8 sos = base ? BD_R : BD_L;
    /* W1: a mark takes the class of what it is on */
    for (int i = 0; i < n; i++) if (t[i] == BD_NSM || t[i] == BD_BN) t[i] = i ? t[i - 1] : sos;
    /* W2: European digits after Arabic letters are Arabic numbers; W3: AL is R */
    u8 strong = sos;
    for (int i = 0; i < n; i++) {
        if (t[i] == BD_L || t[i] == BD_R || t[i] == BD_AL) strong = t[i];
        else if (t[i] == BD_EN && strong == BD_AL) t[i] = BD_AN;
    }
    for (int i = 0; i < n; i++) if (t[i] == BD_AL) t[i] = BD_R;
    /* W4: one separator between two numbers of a kind joins them */
    for (int i = 1; i + 1 < n; i++) {
        if (t[i] == BD_ES && t[i - 1] == BD_EN && t[i + 1] == BD_EN) t[i] = BD_EN;
        else if (t[i] == BD_CS && t[i - 1] == t[i + 1] && (t[i - 1] == BD_EN || t[i - 1] == BD_AN)) t[i] = t[i - 1];
    }
    /* W5: a run of terminators beside European digits belongs to them */
    for (int i = 0; i < n; i++) {
        if (t[i] != BD_ET) continue;
        int j = i;
        while (j < n && t[j] == BD_ET) j++;
        int en = (i > 0 && t[i - 1] == BD_EN) || (j < n && t[j] == BD_EN);
        for (int k = i; k < j; k++) t[k] = en ? BD_EN : BD_ON;
        i = j - 1;
    }
    /* W6: the separators left are neutral; W7: European digits after L are L */
    for (int i = 0; i < n; i++) if (t[i] == BD_ES || t[i] == BD_ET || t[i] == BD_CS) t[i] = BD_ON;
    strong = sos;
    for (int i = 0; i < n; i++) {
        if (t[i] == BD_L || t[i] == BD_R) strong = t[i];
        else if (t[i] == BD_EN && strong == BD_L) t[i] = BD_L;
    }
    /* N1, N2: neutrals between two of the same direction take it; else the paragraph's */
    for (int i = 0; i < n; i++) {
        if (t[i] != BD_ON && t[i] != BD_WS) continue;
        int j = i;
        while (j < n && (t[j] == BD_ON || t[j] == BD_WS)) j++;
        int before = i ? (t[i - 1] == BD_L ? 0 : 1) : base, after = j < n ? (t[j] == BD_L ? 0 : 1) : base;
        u8 d = before == after ? (before ? BD_R : BD_L) : (base ? BD_R : BD_L);
        for (int k = i; k < j; k++) t[k] = d;
        i = j - 1;
    }
    /* I1, I2 */
    for (int i = 0; i < n; i++) {
        if (!base) lv[i] = t[i] == BD_R ? 1 : t[i] == BD_AN || t[i] == BD_EN ? 2 : 0;
        else lv[i] = t[i] == BD_L || t[i] == BD_EN || t[i] == BD_AN ? 2 : 1;
    }
    /* L1: white space at the end goes back to the paragraph's level */
    for (int i = n - 1; i >= 0 && sh_bidi(cp[i]) == BD_WS; i--) lv[i] = (u8)base;
}

/* ---------------------------------------------------------------- Unicode: marks, Arabic joining, Indic categories */

static int sh_is_mark(u32 c) {
    if (c >= 0x300 && c <= 0x36F) return 1;
    if (c >= 0x483 && c <= 0x489) return 1;
    if (c >= 0x591 && c <= 0x5C7) return c != 0x5BE && c != 0x5C0 && c != 0x5C3 && c != 0x5C6;
    if ((c >= 0x610 && c <= 0x61A) || (c >= 0x64B && c <= 0x65F) || c == 0x670 || (c >= 0x6D6 && c <= 0x6DC) || (c >= 0x6DF && c <= 0x6E4) ||
        c == 0x6E7 || c == 0x6E8 || (c >= 0x6EA && c <= 0x6ED) || (c >= 0x8D3 && c <= 0x8FF && c != 0x8E2)) return 1;
    if (c == 0xE31 || (c >= 0xE34 && c <= 0xE3A) || (c >= 0xE47 && c <= 0xE4E)) return 1;
    if (c == 0xEB1 || (c >= 0xEB4 && c <= 0xEBC) || (c >= 0xEC8 && c <= 0xECE)) return 1;
    if (c >= 0x1AB0 && c <= 0x1AFF) return 1;
    if (c >= 0x1DC0 && c <= 0x1DFF) return 1;
    if (c >= 0x20D0 && c <= 0x20FF) return 1;
    if (c >= 0xFE20 && c <= 0xFE2F) return 1;
    if (c >= 0x135D && c <= 0x135F) return 1;
    return 0;
}

enum { JT_U, JT_R, JT_D, JT_C, JT_T };
static int sh_join(u32 c) {
    if (c == 0x200D || c == 0x640 || c == 0x7FA) return JT_C;
    if (sh_is_mark(c)) return JT_T;
    if (c < 0x620 || c > 0x8FF) return JT_U;
    if (c >= 0x620 && c <= 0x64A) {
        switch (c) {
        case 0x621: return JT_U;
        case 0x622: case 0x623: case 0x624: case 0x625: case 0x627: case 0x629: case 0x62F: case 0x630: case 0x631: case 0x632: case 0x648:
            return JT_R;
        }
        return JT_D;
    }
    if (c >= 0x66E && c <= 0x66F) return JT_D;
    if ((c >= 0x671 && c <= 0x673) || (c >= 0x675 && c <= 0x677) || (c >= 0x688 && c <= 0x699) || c == 0x6C0 || (c >= 0x6C3 && c <= 0x6CB) ||
        c == 0x6CD || c == 0x6CF || c == 0x6D2 || c == 0x6D3 || c == 0x6D5 || c == 0x6EE || c == 0x6EF) return JT_R;
    if ((c >= 0x678 && c <= 0x687) || (c >= 0x69A && c <= 0x6BF) || c == 0x6C1 || c == 0x6C2 || c == 0x6CC || c == 0x6CE || c == 0x6D0 ||
        c == 0x6D1 || (c >= 0x6FA && c <= 0x6FC) || c == 0x6FF) return JT_D;
    if (c >= 0x750 && c <= 0x77F) return (c >= 0x759 && c <= 0x75B) || c == 0x76B || c == 0x76C || (c >= 0x771 && c <= 0x772) || (c >= 0x778 && c <= 0x779) ? JT_R : JT_D;
    if (c >= 0x8A0 && c <= 0x8C8) return (c >= 0x8AA && c <= 0x8AC) || c == 0x8AE || c == 0x8B1 || c == 0x8B2 || c == 0x8B9 ? JT_R : JT_D;
    return JT_U;
}

/* Indic: each block's 128 letters, by their place in it (the blocks follow one plan, ISCII's):
 *   C consonant  R ra (a consonant that can become reph)  V independent vowel  N nukta  H virama  S anusvara, visarga
 *   l r t b      a matra drawn left of, right of, over, under its consonant   D a split matra (decomposed first)
 *   Y Malayalam's dot reph   M a medial consonant   p a placeholder   A a vedic sign   . anything else */
static const char *const IND[10] = {
    /* Devanagari */ "SSSSVVVVVVVVVVVV" "VVVVVCCCCCCCCCCC" "CCCCCCCCCCCCCCCC" "RCCCCCCCCCtrN.rl" "rbbbbttttrrrrHlr" ".AAAAtbbCCCCCCCC" "VVbb............" "..VVVVVVCCCCCCCC",
    /* Bengali */    ".SSS.VVVVVVVV..V" "V..VVCCCCCCCCCCC" "CCCCCCCCC.CCCCCC" "R.C...CCCC..N.rl" "rbbbb..ll..DDHC." ".......r....CC.C" "VVbb............" "RC..............",
    /* Gurmukhi */   ".SSS.VVVVVV....V" "V..VVCCCCCCCCCCC" "CCCCCCCCC.CCCCCC" "R.CC.CC.CC..N.rl" "rbb....tt..ttH.." ".S.......CCCC.C." "................" "SSpp.M..........",
    /* Gujarati */   ".SSS.VVVVVVVVV.V" "VV.VVCCCCCCCCCCC" "CCCCCCCCC.CCCCCC" "R.CC.CCCCC..N.rl" "rbbbbt.ttr.rrH.." "................" "VVbb............" ".........C......",
    /* Oriya */      ".SSS.VVVVVVVV..V" "V..VVCCCCCCCCCCC" "CCCCCCCCC.CCCCCC" "R.CC.CCCCC..N.rt" "rbbbb..lD..DDH.." ".....ttr....CC.C" "VVbb............" ".C..............",
    /* Tamil */      "..S..VVVVVV...VV" "V.VVVC...CC.C.CC" "...CC...CCC...CC" "RCCCCCCCCC....rr" "trr...lll.DDDH.." ".......r........" "................" "................",
    /* Telugu */     "SSSSSVVVVVVVV.VV" "V.VVVCCCCCCCCCCC" "CCCCCCCCC.CCCCCC" "RCCCCCCCCC..N.tt" "trrrr.ttD.tttH.." ".....tb.CCC....." "VVbb............" "................",
    /* Kannada */    ".SSS.VVVVVVVV.VV" "V.VVVCCCCCCCCCCC" "CCCCCCCCC.CCCCCC" "RCCC.CCCCC..N.rt" "Drrrr.tDD.DDtH.." ".....rr.......C." "VVbb............" "................",
    /* Malayalam */  "SSSS.VVVVVVVV.VV" "V.VVVCCCCCCCCCCC" "CCCCCCCCCCCCCCCC" "RCCCCCCCCCCHH.rr" "rrrbb.lll.DDDHY." "....CCCr.......V" "VVbb............" "..........CCCCCC",
    /* Sinhala */    ".SSS.VVVVVVVVVVV" "VVVVVVV...CCCCCC" "CCCCCCCCCCCCCCCC" "CC.CCCCCCCCR.C.." "CCCCCCC...H....r" "rrttb.b.rlDlDDDr" "................" "..rr............"};
static const u16 IND_VIRAMA[10] = {0x94D, 0x9CD, 0xA4D, 0xACD, 0xB4D, 0xBCD, 0xC4D, 0xCCD, 0xD4D, 0xDCA};

/* the split matras: what each one is made of */
static int sh_decompose(u32 c, u32 *out) {
    static const u16 tab[][4] = {
        {0x9CB, 0x9C7, 0x9BE, 0}, {0x9CC, 0x9C7, 0x9D7, 0}, {0xB48, 0xB47, 0xB56, 0}, {0xB4B, 0xB47, 0xB3E, 0}, {0xB4C, 0xB47, 0xB57, 0},
        {0xBCA, 0xBC6, 0xBBE, 0}, {0xBCB, 0xBC7, 0xBBE, 0}, {0xBCC, 0xBC6, 0xBD7, 0}, {0xC48, 0xC46, 0xC56, 0}, {0xCC0, 0xCBF, 0xCD5, 0},
        {0xCC7, 0xCC6, 0xCD5, 0}, {0xCC8, 0xCC6, 0xCD6, 0}, {0xCCA, 0xCC6, 0xCC2, 0}, {0xCCB, 0xCC6, 0xCC2, 0xCD5}, {0xD4A, 0xD46, 0xD3E, 0},
        {0xD4B, 0xD47, 0xD3E, 0}, {0xD4C, 0xD46, 0xD57, 0}, {0xDDA, 0xDD9, 0xDCA, 0}, {0xDDC, 0xDD9, 0xDCF, 0}, {0xDDD, 0xDD9, 0xDCF, 0xDCA},
        {0xDDE, 0xDD9, 0xDDF, 0},
        /* Khmer: the vowels with a part before the consonant */
        {0x17BE, 0x17C1, 0x17BE, 0}, {0x17BF, 0x17C1, 0x17BF, 0}, {0x17C0, 0x17C1, 0x17C0, 0}, {0x17C4, 0x17C1, 0x17C4, 0}, {0x17C5, 0x17C1, 0x17C5, 0}};
    for (usize i = 0; i < sizeof tab / sizeof tab[0]; i++)
        if (tab[i][0] == c) { out[0] = tab[i][1]; out[1] = tab[i][2]; if (tab[i][3]) { out[2] = tab[i][3]; return 3; } return 2; }
    return 0;
}

/* Indic categories and positions (HarfBuzz's, the ones used here) */
enum { IC_X, IC_C, IC_V, IC_N, IC_H, IC_ZWNJ, IC_ZWJ, IC_M, IC_SM, IC_A, IC_PLACE, IC_DOTTED, IC_RA, IC_REPHA, IC_CM };
enum { IP_START, IP_RA_TO_BECOME_REPH, IP_PRE_M, IP_PRE_C, IP_BASE_C, IP_AFTER_MAIN, IP_ABOVE_C, IP_BEFORE_SUB, IP_BELOW_C, IP_AFTER_SUB,
       IP_BEFORE_POST, IP_POST_C, IP_AFTER_POST, IP_FINAL_C, IP_SMVD, IP_END };

static int ind_matra_pos(int sc, u32 u, char k) {     /* k: l r t b */
    if (k == 'l') return IP_PRE_M;
    if (k == 'r') switch (sc) {
        case SC_DEVA: return IP_AFTER_SUB;
        case SC_TELU: return u <= 0xC42 ? IP_BEFORE_SUB : IP_AFTER_SUB;
        case SC_KNDA: return u < 0xCC3 || u > 0xCD6 ? IP_BEFORE_SUB : IP_AFTER_SUB;
        case SC_SINH: return IP_AFTER_SUB;
        default: return IP_AFTER_POST;
    }
    if (k == 't') switch (sc) {
        case SC_GURU: return IP_AFTER_POST;
        case SC_ORYA: return IP_AFTER_MAIN;
        case SC_TELU: case SC_KNDA: return IP_BEFORE_SUB;
        default: return IP_AFTER_SUB;
    }
    switch (sc) {                                    /* below */
    case SC_GURU: case SC_GUJR: case SC_TAML: case SC_MLYM: return IP_AFTER_POST;
    case SC_TELU: case SC_KNDA: return IP_BEFORE_SUB;
    default: return IP_AFTER_SUB;
    }
}

static void ind_props(int sc, u32 u, u8 *cat, u8 *pos) {
    *cat = IC_X; *pos = IP_END;
    if (u == 0x200C) { *cat = IC_ZWNJ; return; }
    if (u == 0x200D) { *cat = IC_ZWJ; return; }
    if (u == 0xA0 || u == 0x2010 || u == 0x2011 || u == 0x2012 || u == 0x2013 || u == 0x2014 || u == 0xD7) { *cat = IC_PLACE; *pos = IP_BASE_C; return; }
    if (u == 0x25CC) { *cat = IC_DOTTED; *pos = IP_BASE_C; return; }
    if (!SC_INDIC(sc)) return;
    u32 base = 0x900 + (u32)(sc - SC_DEVA) * 0x80;
    if (u < base || u >= base + 0x80) return;
    char k = IND[sc - SC_DEVA][u - base];
    switch (k) {
    case 'C': *cat = IC_C; *pos = IP_BASE_C; break;
    case 'R': *cat = IC_RA; *pos = IP_BASE_C; break;
    case 'V': *cat = IC_V; *pos = IP_BASE_C; break;
    case 'N': *cat = IC_N; break;
    case 'H': *cat = IC_H; break;
    case 'S': *cat = IC_SM; *pos = IP_SMVD; break;
    case 'A': *cat = IC_A; *pos = IP_SMVD; break;
    case 'Y': *cat = IC_REPHA; break;
    case 'M': *cat = IC_CM; *pos = IP_AFTER_MAIN; break;
    case 'p': *cat = IC_PLACE; *pos = IP_BASE_C; break;
    case 'l': case 'r': case 't': case 'b': *cat = IC_M; *pos = (u8)ind_matra_pos(sc, u, k); break;
    }
    if (sc == SC_SINH && u == 0xDCA) *cat = IC_H;
}

/* ---------------------------------------------------------------- the glyph buffer */
enum { GF_SUBST = 1, GF_LIGATED = 2, GF_MULT = 4 };
typedef struct {
    u32 cp, mask;
    i32 gid, cluster;
    i32 xadv, xoff, yoff;                            /* font units; a mark's offsets are from its base's origin */
    i16 attach;                                      /* the glyph it hangs on (-1 none) */
    u8 atype;                                        /* 1 a mark, 2 cursive */
    u8 cls;                                          /* GDEF: 1 base, 2 ligature, 3 mark, 4 component */
    u8 cat, pos, syl, flags, ign, form;
} SG;

typedef struct {
    Font *f;
    SG *g;
    int n;
    int gpos;                                        /* the table being applied: 0 GSUB, 1 GPOS */
    const u8 *tab;                                   /* GSUB or GPOS */
    u16 flag, mset;
    int per_syl, auto_zwj, auto_zwnj, rtl, depth;
} Sh;

static const u8 *sh_gdef(const Font *f) { return f->base->gdef ? f->base->b + f->base->gdef : 0; }

static int sh_class(const Font *f, int gid, u32 cp) {
    const u8 *gd = sh_gdef(f);
    if (gd && be16(gd + 4)) { int k = tx_class(gd + be16(gd + 4), gid); if (k) return k; }
    return sh_is_mark(cp) ? 3 : 1;
}
static int sh_markclass(const Font *f, int gid) {
    const u8 *gd = sh_gdef(f);
    return gd && be16(gd + 10) ? tx_class(gd + be16(gd + 10), gid) : 0;
}
static int sh_in_set(const Font *f, int set, int gid) {
    const u8 *gd = sh_gdef(f);
    if (!gd || be32(gd) < 0x00010002u || !be16(gd + 12)) return 0;
    const u8 *ms = gd + be16(gd + 12);
    if (set >= be16(ms + 2)) return 0;
    return tx_coverage(ms + be32(ms + 4 + 4 * set), gid) >= 0;
}

static void sh_set(Sh *c, int i, int gid, int flags) {
    SG *g = &c->g[i];
    g->gid = gid;
    g->flags |= (u8)flags;
    const u8 *gd = sh_gdef(c->f);
    if (gd && be16(gd + 4)) { int k = tx_class(gd + be16(gd + 4), gid); g->cls = (u8)(k ? k : 1); }
}
static int sh_insert(Sh *c, int at, int count) {     /* count copies of glyph at, after it */
    if (c->n + count > SH_CAP) return 0;
    for (int k = c->n - 1; k > at; k--) c->g[k + count] = c->g[k];
    for (int k = 1; k <= count; k++) c->g[at + k] = c->g[at];
    c->n += count;
    return 1;
}
static void sh_delete(Sh *c, int at) {
    for (int k = at; k + 1 < c->n; k++) c->g[k] = c->g[k + 1];
    c->n--;
}

static int sh_ignored(const Sh *c, int i) {
    const SG *g = &c->g[i];
    if (g->ign == 1) return c->auto_zwj;
    if (g->ign == 2) return c->auto_zwnj;
    if (g->ign == 3) return 1;
    int k = g->cls;
    if ((c->flag & 2) && k == 1) return 1;
    if ((c->flag & 4) && k == 2) return 1;
    if ((c->flag & 8) && k == 3) return 1;
    if (k == 3) {
        if (c->flag & 0x10) return !sh_in_set(c->f, c->mset, g->gid);
        if (c->flag & 0xFF00) return sh_markclass(c->f, g->gid) != (c->flag >> 8);
    }
    return 0;
}
static int sh_next(const Sh *c, int i) {
    for (int j = i + 1; j < c->n; j++) {
        if (c->per_syl && c->g[j].syl != c->g[i].syl) return -1;
        if (!sh_ignored(c, j)) return j;
    }
    return -1;
}
static int sh_prev(const Sh *c, int i) {
    for (int j = i - 1; j >= 0; j--) {
        if (c->per_syl && c->g[j].syl != c->g[i].syl) return -1;
        if (!sh_ignored(c, j)) return j;
    }
    return -1;
}

/* ---------------------------------------------------------------- OpenType layout: the tables */
static const u8 *ot_lookup(const u8 *tab, int i) {
    const u8 *ll = tab + be16(tab + 8);
    return i >= 0 && i < be16(ll) ? ll + be16(ll + 2 + 2 * i) : 0;
}

/* the language system for a script (tags tried in order) and a language; 0 if the font has none */
static const u8 *ot_langsys(const u8 *tab, const u32 *scripts, u32 lang) {
    if (!tab) return 0;
    const u8 *sl = tab + be16(tab + 4);
    int ns = be16(sl);
    for (int s = 0; scripts[s]; s++)
        for (int i = 0; i < ns; i++) {
            const u8 *r = sl + 2 + 6 * i;
            if (be32(r) != scripts[s]) continue;
            const u8 *sc = sl + be16(r + 4);
            if (lang) {
                int nl = be16(sc + 2);
                for (int k = 0; k < nl; k++) if (be32(sc + 4 + 6 * k) == lang) return sc + be16(sc + 4 + 6 * k + 4);
            }
            if (be16(sc)) return sc + be16(sc);
            if (be16(sc + 2)) return sc + be16(sc + 4 + 4);
        }
    return 0;
}

/* the lookups a feature has in this language system; n of them into out */
static int ot_feature(const u8 *tab, const u8 *ls, u32 tag, u16 *out, int max) {
    if (!tab || !ls) return 0;
    const u8 *fl = tab + be16(tab + 6);
    int nf = be16(ls + 4), n = 0;
    for (int k = 0; k < nf; k++) {
        int fi = be16(ls + 6 + 2 * k);
        if (fi >= be16(fl)) continue;
        const u8 *rec = fl + 2 + 6 * fi;
        if (be32(rec) != tag) continue;
        const u8 *ft = fl + be16(rec + 4);
        int nl = be16(ft + 2);
        for (int j = 0; j < nl && n < max; j++) out[n++] = be16(ft + 4 + 2 * j);
        return n;
    }
    return 0;
}

static int sh_apply(Sh *c, const u8 *lk, int i);

/* ---------------------------------------------------------------- contextual lookups: one matcher for both tables */
typedef struct { int kind; const u8 *base, *cd; } Mt;   /* kind 0 glyph ids, 1 classes (cd), 2 coverages (offsets from base) */
static int mt_ok(const Mt *m, const u8 *v, int gid) {
    u16 x = be16(v);
    if (m->kind == 0) return gid == x;
    if (m->kind == 1) return tx_class(m->cd, gid) == x;
    return tx_coverage(m->base + x, gid) >= 0;
}
/* the input (first already checked unless check_first), then backtrack and lookahead; pos: the input's places */
static int mt_match(Sh *c, int i, const Mt *in, const u8 *iv, int icount, int check_first, const Mt *bk, const u8 *bv, int bcount,
                    const Mt *la, const u8 *lv, int lcount, int *pos) {
    if (icount < 1 || icount > 64) return 0;
    if (check_first && !mt_ok(in, iv, c->g[i].gid)) return 0;
    pos[0] = i;
    int j = i;
    for (int k = 1; k < icount; k++) {
        j = sh_next(c, j);
        if (j < 0 || !mt_ok(in, iv + 2 * (check_first ? k : k - 1), c->g[j].gid)) return 0;
        pos[k] = j;
    }
    j = i;
    for (int k = 0; k < bcount; k++) { j = sh_prev(c, j); if (j < 0 || !mt_ok(bk, bv + 2 * k, c->g[j].gid)) return 0; }
    j = pos[icount - 1];
    for (int k = 0; k < lcount; k++) { j = sh_next(c, j); if (j < 0 || !mt_ok(la, lv + 2 * k, c->g[j].gid)) return 0; }
    return 1;
}
static int mt_apply(Sh *c, int *pos, int icount, const u8 *rec, int nrec) {
    int end = pos[icount - 1] + 1;
    for (int r = 0; r < nrec; r++) {
        int si = be16(rec + 4 * r), li = be16(rec + 4 * r + 2);
        if (si >= icount) continue;
        const u8 *lk = ot_lookup(c->tab, li);
        if (!lk || c->depth > 6) continue;
        int before = c->n;
        c->depth++;
        sh_apply(c, lk, pos[si]);
        c->depth--;
        int d = c->n - before;
        if (d) { for (int k = si + 1; k < icount; k++) pos[k] += d; end += d; }
    }
    return end > pos[0] ? end : pos[0] + 1;
}

static int sh_context(Sh *c, const u8 *s, int i, int chain) {
    int fmt = be16(s), gid = c->g[i].gid, pos[64];
    if (fmt == 1 || fmt == 2) {
        int k = tx_coverage(s + be16(s + 2), gid);
        if (k < 0) return -1;
        Mt in = {fmt == 1 ? 0 : 1, s, 0}, bk = in, la = in;
        const u8 *sets;
        int nsets, idx = k;
        if (fmt == 2) {
            if (chain) { bk.cd = s + be16(s + 4); in.cd = s + be16(s + 6); la.cd = s + be16(s + 8); nsets = be16(s + 10); sets = s + 12; }
            else { in.cd = s + be16(s + 4); nsets = be16(s + 6); sets = s + 8; }
            idx = tx_class(in.cd, gid);
        } else { nsets = be16(s + 4); sets = s + 6; }
        if (idx >= nsets || !be16(sets + 2 * idx)) return -1;
        const u8 *set = s + be16(sets + 2 * idx);
        int nr = be16(set);
        for (int r = 0; r < nr; r++) {
            const u8 *rule = set + be16(set + 2 + 2 * r);
            if (chain) {
                int nb = be16(rule);
                const u8 *bv = rule + 2, *p = bv + 2 * nb;
                int ni = be16(p);
                const u8 *iv = p + 2;
                p = iv + 2 * (ni - 1);
                int nla = be16(p);
                const u8 *lv = p + 2;
                p = lv + 2 * nla;
                int nrec = be16(p);
                if (mt_match(c, i, &in, iv, ni, 0, &bk, bv, nb, &la, lv, nla, pos)) return mt_apply(c, pos, ni, p + 2, nrec);
            } else {
                int ni = be16(rule), nrec = be16(rule + 2);
                const u8 *iv = rule + 4;
                if (mt_match(c, i, &in, iv, ni, 0, 0, 0, 0, 0, 0, 0, pos)) return mt_apply(c, pos, ni, iv + 2 * (ni - 1), nrec);
            }
        }
        return -1;
    }
    if (fmt == 3) {
        Mt cv = {2, s, 0};
        if (chain) {
            int nb = be16(s + 2);
            const u8 *bv = s + 4, *p = bv + 2 * nb;
            int ni = be16(p);
            const u8 *iv = p + 2;
            p = iv + 2 * ni;
            int nla = be16(p);
            const u8 *lv = p + 2;
            p = lv + 2 * nla;
            if (mt_match(c, i, &cv, iv, ni, 1, &cv, bv, nb, &cv, lv, nla, pos)) return mt_apply(c, pos, ni, p + 2, be16(p));
        } else {
            int ni = be16(s + 2), nrec = be16(s + 4);
            const u8 *iv = s + 6;
            if (mt_match(c, i, &cv, iv, ni, 1, 0, 0, 0, 0, 0, 0, pos)) return mt_apply(c, pos, ni, iv + 2 * ni, nrec);
        }
    }
    return -1;
}

/* ---------------------------------------------------------------- GSUB */
static int sub_apply(Sh *c, int t, const u8 *s, int i) {
    SG *g = c->g;
    int gid = g[i].gid, fmt = be16(s);
    switch (t) {
    case 1: {
        int k = tx_coverage(s + be16(s + 2), gid);
        if (k < 0) return -1;
        int ng = fmt == 1 ? (gid + bes16(s + 4)) & 0xFFFF : k < be16(s + 4) ? be16(s + 6 + 2 * k) : gid;
        sh_set(c, i, ng, GF_SUBST);
        return i + 1;
    }
    case 2: {
        int k = tx_coverage(s + be16(s + 2), gid);
        if (k < 0 || k >= be16(s + 4)) return -1;
        const u8 *seq = s + be16(s + 6 + 2 * k);
        int cnt = be16(seq);
        if (cnt == 0) { sh_delete(c, i); return i; }
        if (cnt > 1 && !sh_insert(c, i, cnt - 1)) return -1;
        for (int j = 0; j < cnt; j++) sh_set(c, i + j, be16(seq + 2 + 2 * j), GF_SUBST | (cnt > 1 ? GF_MULT : 0));
        return i + cnt;
    }
    case 3: {
        int k = tx_coverage(s + be16(s + 2), gid);
        if (k < 0 || k >= be16(s + 4)) return -1;
        const u8 *set = s + be16(s + 6 + 2 * k);
        if (be16(set)) sh_set(c, i, be16(set + 2), GF_SUBST);
        return i + 1;
    }
    case 4: {
        int k = tx_coverage(s + be16(s + 2), gid);
        if (k < 0 || k >= be16(s + 4)) return -1;
        const u8 *ls = s + be16(s + 6 + 2 * k);
        int nl = be16(ls);
        for (int l = 0; l < nl; l++) {
            const u8 *lig = ls + be16(ls + 2 + 2 * l);
            int lg = be16(lig), cc = be16(lig + 2), pos[32], ok = 1, j = i;
            if (cc < 1 || cc > 32) continue;
            pos[0] = i;
            for (int m = 1; m < cc && ok; m++) {
                j = sh_next(c, j);
                if (j < 0 || g[j].gid != be16(lig + 4 + 2 * (m - 1))) ok = 0;
                else pos[m] = j;
            }
            if (!ok) continue;
            int cl = g[i].cluster;
            for (int m = 1; m < cc; m++) if (g[pos[m]].cluster < cl) cl = g[pos[m]].cluster;
            sh_set(c, i, lg, GF_SUBST | (cc > 1 ? GF_LIGATED : 0));
            if (cc > 1) g[i].flags &= (u8)~GF_MULT;
            g[i].cluster = cl;
            for (int m = cc - 1; m >= 1; m--) sh_delete(c, pos[m]);
            return i + 1;
        }
        return -1;
    }
    case 5: return sh_context(c, s, i, 0);
    case 6: return sh_context(c, s, i, 1);
    case 8: {
        int k = tx_coverage(s + be16(s + 2), gid);
        if (k < 0) return -1;
        int nb = be16(s + 4);
        const u8 *bv = s + 6, *p = bv + 2 * nb;
        int nla = be16(p);
        const u8 *lv = p + 2;
        p = lv + 2 * nla;
        int j = i;
        for (int m = 0; m < nb; m++) { j = sh_prev(c, j); if (j < 0 || tx_coverage(s + be16(bv + 2 * m), g[j].gid) < 0) return -1; }
        j = i;
        for (int m = 0; m < nla; m++) { j = sh_next(c, j); if (j < 0 || tx_coverage(s + be16(lv + 2 * m), g[j].gid) < 0) return -1; }
        if (k < be16(p)) sh_set(c, i, be16(p + 2 + 2 * k), GF_SUBST);
        return i + 1;
    }
    }
    return -1;
}

/* ---------------------------------------------------------------- GPOS */
static int vr_size(int fmt) { int n = 0; for (int b = 0; b < 8; b++) n += fmt >> b & 1; return 2 * n; }
static void vr_apply(SG *g, const u8 *v, int fmt) {
    if (fmt & 1) { g->xoff += bes16(v); v += 2; }
    if (fmt & 2) { g->yoff += bes16(v); v += 2; }
    if (fmt & 4) { g->xadv += bes16(v); v += 2; }
}
static void anchor(const u8 *a, i32 *x, i32 *y) { *x = bes16(a + 2); *y = bes16(a + 4); }

static int pos_apply(Sh *c, int t, const u8 *s, int i) {
    SG *g = c->g;
    int gid = g[i].gid, fmt = be16(s);
    switch (t) {
    case 1: {
        int k = tx_coverage(s + be16(s + 2), gid);
        if (k < 0) return -1;
        int vf = be16(s + 4);
        if (fmt == 1) vr_apply(&g[i], s + 6, vf);
        else if (k < be16(s + 6)) vr_apply(&g[i], s + 8 + k * vr_size(vf), vf);
        return i + 1;
    }
    case 2: {
        int k = tx_coverage(s + be16(s + 2), gid);
        if (k < 0) return -1;
        int j = sh_next(c, i);
        if (j < 0) return -1;
        int f1 = be16(s + 4), f2 = be16(s + 6), v1 = vr_size(f1), v2 = vr_size(f2);
        if (fmt == 1) {
            if (k >= be16(s + 8)) return -1;
            const u8 *set = s + be16(s + 10 + 2 * k);
            int n = be16(set), lo = 0, hi = n, rec = 2 + v1 + v2, r = g[j].gid;
            while (lo < hi) {
                int mid = (lo + hi) / 2, x = be16(set + 2 + rec * mid);
                if (x == r) {
                    vr_apply(&g[i], set + 2 + rec * mid + 2, f1);
                    vr_apply(&g[j], set + 2 + rec * mid + 2 + v1, f2);
                    return f2 ? j + 1 : j;
                }
                if (x < r) lo = mid + 1; else hi = mid;
            }
            return -1;
        }
        int c1 = tx_class(s + be16(s + 8), gid), c2 = tx_class(s + be16(s + 10), g[j].gid), n1 = be16(s + 12), n2 = be16(s + 14);
        if (c1 >= n1 || c2 >= n2) return -1;
        const u8 *v = s + 16 + (c1 * n2 + c2) * (v1 + v2);
        vr_apply(&g[i], v, f1);
        vr_apply(&g[j], v + v1, f2);
        return f2 ? j + 1 : j;
    }
    case 3: {                                        /* cursive: this glyph's entry to the previous one's exit */
        const u8 *cov = s + be16(s + 2);
        int k = tx_coverage(cov, gid);
        if (k < 0 || !be16(s + 6 + 4 * k)) return -1;
        int j = sh_prev(c, i);
        if (j < 0) return -1;
        int kp = tx_coverage(cov, g[j].gid);
        if (kp < 0 || !be16(s + 6 + 4 * kp + 2)) return -1;
        i32 ex, ey, nx, ny;
        anchor(s + be16(s + 6 + 4 * kp + 2), &ex, &ey);
        anchor(s + be16(s + 6 + 4 * k), &nx, &ny);
        if (!c->rtl) {
            g[j].xadv = ex + g[j].xoff;
            i32 d = nx + g[i].xoff;
            g[i].xadv -= d; g[i].xoff -= d;
        } else {
            i32 d = ex + g[j].xoff;
            g[j].xadv -= d; g[j].xoff -= d;
            g[i].xadv = nx + g[i].xoff;
        }
        int child = j, parent = i;
        i32 yo = ny - ey;
        if (!(c->flag & 1)) { child = i; parent = j; yo = -yo; }
        if (g[parent].atype == 2 && g[parent].attach == child) { g[parent].atype = 0; g[parent].attach = -1; g[parent].yoff = 0; }
        g[child].atype = 2; g[child].attach = (i16)parent; g[child].yoff = yo;
        return i + 1;
    }
    case 4: case 5: case 6: {
        if (g[i].cls != 3) return -1;
        int mi = tx_coverage(s + be16(s + 2), gid);
        if (mi < 0) return -1;
        int ncls = be16(s + 6);
        const u8 *ma = s + be16(s + 8), *ba = s + be16(s + 10);
        int j;
        if (t == 6) {
            u16 kept = c->flag;                      /* a lookup that skips letters must still stop at one: the mark before is of the same letter */
            c->flag &= (u16)~0xEu;
            j = sh_prev(c, i);
            c->flag = kept;
            if (j < 0 || g[j].cls != 3) return -1;
        } else {
            for (j = i - 1; j >= 0 && (g[j].cls == 3 || g[j].ign); j--) {}
            if (j < 0) return -1;
        }
        int bi = tx_coverage(s + be16(s + 4), g[j].gid);
        if (bi < 0 || mi >= be16(ma)) return -1;
        int mc = be16(ma + 2 + 4 * mi);
        if (mc >= ncls) return -1;
        const u8 *mark_a = ma + be16(ma + 2 + 4 * mi + 2), *base_a;
        if (t == 5) {
            if (bi >= be16(ba)) return -1;
            const u8 *la = ba + be16(ba + 2 + 2 * bi);
            int ncomp = be16(la), comp = ncomp - 1;
            if (comp < 0) return -1;
            u16 off = be16(la + 2 + (comp * ncls + mc) * 2);
            if (!off) return -1;
            base_a = la + off;
        } else {
            if (bi >= be16(ba)) return -1;
            u16 off = be16(ba + 2 + (bi * ncls + mc) * 2);
            if (!off) return -1;
            base_a = ba + off;
        }
        i32 bx, by, mx, my;
        anchor(base_a, &bx, &by);
        anchor(mark_a, &mx, &my);
        g[i].xoff = bx - mx; g[i].yoff = by - my;
        g[i].attach = (i16)j; g[i].atype = 1;
        return i + 1;
    }
    case 7: return sh_context(c, s, i, 0);
    case 8: return sh_context(c, s, i, 1);
    }
    return -1;
}

static int sh_apply(Sh *c, const u8 *lk, int i) {
    if (i < 0 || i >= c->n) return -1;
    u16 sf = c->flag, sm = c->mset;
    int type = be16(lk), nsub = be16(lk + 4), r = -1;
    c->flag = be16(lk + 2);
    c->mset = (c->flag & 0x10) ? be16(lk + 6 + 2 * nsub) : 0;
    if (!sh_ignored(c, i))
        for (int s = 0; s < nsub && r < 0; s++) {
            const u8 *st = lk + be16(lk + 6 + 2 * s);
            int t = type;
            if (t == (c->gpos ? 9 : 7)) { t = be16(st + 2); st += be32(st + 4); }
            r = c->gpos ? pos_apply(c, t, st, i) : sub_apply(c, t, st, i);
        }
    c->flag = sf; c->mset = sm;
    return r;
}

static int sh_lookup_type(const Sh *c, const u8 *lk) {
    int t = be16(lk);
    if (t == (c->gpos ? 9 : 7) && be16(lk + 4)) { const u8 *st = lk + be16(lk + 6); t = be16(st + 2); }
    return t;
}

/* one lookup over the whole buffer, on the glyphs that have mask */
static void sh_run(Sh *c, const u8 *lk, u32 mask) {
    if (!c->gpos && sh_lookup_type(c, lk) == 8) {
        for (int i = c->n - 1; i >= 0; i--) if (c->g[i].mask & mask) sh_apply(c, lk, i);
        return;
    }
    for (int i = 0; i < c->n;) {
        if (!(c->g[i].mask & mask)) { i++; continue; }
        int r = sh_apply(c, lk, i);
        i = r < 0 ? i + 1 : r;
    }
}

/* a stage: the lookups of these features, in the lookup list's order, each on its feature's glyphs */
typedef struct { u32 tag, mask; } Feat;
static void sh_stage(Sh *c, const u8 *ls, const Feat *fs, int nf) {
    if (!c->tab || !ls) return;
    static u16 idx[512];
    static u32 msk[512];
    int n = 0;
    u16 tmp[256];
    for (int k = 0; k < nf; k++) {
        int m = ot_feature(c->tab, ls, fs[k].tag, tmp, 256);
        for (int j = 0; j < m; j++) {
            int found = -1;
            for (int q = 0; q < n; q++) if (idx[q] == tmp[j]) { found = q; break; }
            if (found >= 0) msk[found] |= fs[k].mask;
            else if (n < 512) { idx[n] = tmp[j]; msk[n] = fs[k].mask; n++; }
        }
    }
    for (int a = 1; a < n; a++)                      /* in the list's order */
        for (int b = a; b > 0 && idx[b] < idx[b - 1]; b--) {
            u16 t = idx[b]; idx[b] = idx[b - 1]; idx[b - 1] = t;
            u32 m = msk[b]; msk[b] = msk[b - 1]; msk[b - 1] = m;
        }
    for (int k = 0; k < n; k++) { const u8 *lk = ot_lookup(c->tab, idx[k]); if (lk) sh_run(c, lk, msk[k]); }
}

/* would this feature turn exactly these glyphs into something (and nothing around them needed)? */
static int sh_would(Font *f, const u8 *ls, u32 tag, const int *gids, int n) {
    if (!f->base->gsub || !ls) return 0;
    const u8 *tab = f->base->b + f->base->gsub;
    u16 lks[64];
    int m = ot_feature(tab, ls, tag, lks, 64);
    for (int k = 0; k < m; k++) {
        const u8 *lk = ot_lookup(tab, lks[k]);
        if (!lk) continue;
        int type = be16(lk), nsub = be16(lk + 4);
        for (int s = 0; s < nsub; s++) {
            const u8 *st = lk + be16(lk + 6 + 2 * s);
            int t = type;
            if (t == 7) { t = be16(st + 2); st += be32(st + 4); }
            int fmt = be16(st), cov = tx_coverage(st + be16(st + 2), gids[0]);
            if (t >= 1 && t <= 3) { if (n == 1 && cov >= 0) return 1; continue; }
            if (t == 4) {
                if (cov < 0 || cov >= be16(st + 4)) continue;
                const u8 *lset = st + be16(st + 6 + 2 * cov);
                for (int l = 0; l < be16(lset); l++) {
                    const u8 *lig = lset + be16(lset + 2 + 2 * l);
                    if (be16(lig + 2) != n) continue;
                    int ok = 1;
                    for (int q = 1; q < n && ok; q++) ok = be16(lig + 4 + 2 * (q - 1)) == gids[q];
                    if (ok) return 1;
                }
                continue;
            }
            if ((t == 5 || t == 6) && fmt == 3) {
                const u8 *p = st + 2;
                if (t == 6) { if (be16(p)) continue; p += 2; }
                int ni = be16(p);
                if (ni != n) continue;
                const u8 *iv = t == 6 ? p + 2 : st + 6;
                if (t == 6) { const u8 *q = iv + 2 * ni; if (be16(q)) continue; }
                int ok = 1;
                for (int q = 0; q < n && ok; q++) ok = tx_coverage(st + be16(iv + 2 * q), gids[q]) >= 0;
                if (ok) return 1;
            }
        }
    }
    return 0;
}

/* ---------------------------------------------------------------- the masks of the features applied by place */
#define M_GLOBAL 1u
#define M_ISOL 2u
#define M_FINA 4u
#define M_MEDI 8u
#define M_INIT 16u
#define M_RPHF 32u
#define M_HALF 64u
#define M_BLWF 128u
#define M_ABVF 256u
#define M_PSTF 512u
#define M_PREF 1024u
#define M_IINIT 2048u
#define M_CFAR 4096u

static const Feat F_PRE[] = {{0x6C6F636Cu, M_GLOBAL}, {0x63636D70u, M_GLOBAL}};                 /* locl ccmp */
static const Feat F_DEFAULT[] = {{0x726C6967u, M_GLOBAL}, {0x63616C74u, M_GLOBAL}, {0x6C696761u, M_GLOBAL}, {0x636C6967u, M_GLOBAL},
                                 {0x72636C74u, M_GLOBAL}};                                       /* rlig calt liga clig rclt */
static const Feat F_POS[] = {{0x6B65726Eu, M_GLOBAL}, {0x6D61726Bu, M_GLOBAL}, {0x6D6B6D6Bu, M_GLOBAL}, {0x63757273u, M_GLOBAL},
                             {0x64697374u, M_GLOBAL}, {0x6162766Du, M_GLOBAL}, {0x626C776Du, M_GLOBAL}};   /* kern mark mkmk curs dist abvm blwm */

/* ---------------------------------------------------------------- Arabic */
static void sh_arabic(Sh *c) {
    SG *g = c->g;
    int prev = -1, pt = JT_U;
    for (int i = 0; i < c->n; i++) {
        int t = sh_join(g[i].cp);
        if (t == JT_T) continue;
        g[i].form = 0;
        if (prev >= 0 && (pt == JT_D || pt == JT_C) && (t == JT_R || t == JT_D || t == JT_C)) {
            if (pt == JT_D) g[prev].form = g[prev].form == 2 ? 3 : 4;   /* final then medial; isolated then initial */
            g[i].form = 2;
        } else if (t == JT_R || t == JT_D) g[i].form = 1;
        else g[i].form = 0;
        prev = i; pt = t;
    }
    for (int i = 0; i < c->n; i++) {
        int t = sh_join(g[i].cp);
        if (t != JT_R && t != JT_D) continue;
        static const u32 fm[5] = {0, M_ISOL, M_FINA, M_MEDI, M_INIT};
        g[i].mask |= fm[g[i].form ? g[i].form : 1];
    }
}

/* ---------------------------------------------------------------- Indic */
typedef struct { u16 virama; u8 base_sinhala, reph_pos, reph_mode, blwf_post_only; } IndCfg;
enum { RP_AFTER_MAIN, RP_BEFORE_SUB, RP_AFTER_SUB, RP_BEFORE_POST, RP_AFTER_POST };
enum { RM_IMPLICIT, RM_EXPLICIT, RM_LOG };
static IndCfg ind_cfg(int sc) {
    IndCfg k = {IND_VIRAMA[sc - SC_DEVA], 0, RP_BEFORE_POST, RM_IMPLICIT, 0};
    switch (sc) {
    case SC_BENG: k.reph_pos = RP_AFTER_SUB; break;
    case SC_GURU: k.reph_pos = RP_BEFORE_SUB; break;
    case SC_ORYA: k.reph_pos = RP_AFTER_MAIN; break;
    case SC_TAML: k.reph_pos = RP_AFTER_POST; break;
    case SC_TELU: k.reph_pos = RP_AFTER_POST; k.reph_mode = RM_EXPLICIT; k.blwf_post_only = 1; break;
    case SC_KNDA: k.reph_pos = RP_AFTER_POST; k.blwf_post_only = 1; break;
    case SC_MLYM: k.reph_pos = RP_AFTER_MAIN; k.reph_mode = RM_LOG; break;
    case SC_SINH: k.reph_pos = RP_AFTER_MAIN; k.reph_mode = RM_EXPLICIT; k.base_sinhala = 1; break;
    }
    return k;
}
static int ic_consonant(const SG *g) {
    if (g->flags & GF_LIGATED) return 0;
    return g->cat == IC_C || g->cat == IC_RA || g->cat == IC_V || g->cat == IC_PLACE || g->cat == IC_DOTTED || g->cat == IC_CM;
}
static int ic_halant(const SG *g) { return !(g->flags & GF_LIGATED) && g->cat == IC_H; }
static int ic_joiner(const SG *g) { return g->cat == IC_ZWJ || g->cat == IC_ZWNJ; }
static int ic_matra(const SG *g) { return !(g->flags & GF_LIGATED) && g->cat == IC_M; }

/* where the syllable that starts at i ends */
static int ind_syllable(const SG *g, int n, int i) {
    int k = g[i].cat, j = i + 1;
    if (k == IC_REPHA && j < n && (g[j].cat == IC_C || g[j].cat == IC_RA)) { k = g[j].cat; j++; }
    if (k == IC_C || k == IC_RA || k == IC_V || k == IC_PLACE || k == IC_DOTTED) {
        while (j < n && (g[j].cat == IC_N)) j++;
        if (k != IC_V || 1) {
            for (;;) {                               /* (halant consonant)* */
                if (j < n && g[j].cat == IC_ZWJ && j + 1 < n && g[j + 1].cat == IC_H) j++;
                if (j >= n || g[j].cat != IC_H) break;
                int q = j + 1;
                if (q < n && g[q].cat == IC_ZWNJ) { j = q + 1; return j; }   /* halant, ZWNJ: the syllable ends */
                if (q < n && g[q].cat == IC_ZWJ) q++;
                if (q < n && (g[q].cat == IC_C || g[q].cat == IC_RA)) {
                    j = q + 1;
                    while (j < n && g[j].cat == IC_N) j++;
                    continue;
                }
                j++;                                 /* a final halant */
                if (j < n && g[j].cat == IC_ZWJ) j++;
                break;
            }
        }
        while (j < n && g[j].cat == IC_CM) j++;
        while (j < n && (g[j].cat == IC_M || g[j].cat == IC_N || g[j].cat == IC_ZWJ || g[j].cat == IC_ZWNJ ||
                         (g[j].cat == IC_H && j > i && g[j - 1].cat == IC_M))) {
            if (g[j].cat == IC_ZWNJ || g[j].cat == IC_ZWJ) { if (j + 1 < n && g[j + 1].cat == IC_M) { j++; continue; } break; }
            j++;
        }
        while (j < n && (g[j].cat == IC_SM || g[j].cat == IC_A)) j++;
        return j;
    }
    /* anything else: one letter and the marks on it */
    while (j < n && (g[j].cat == IC_M || g[j].cat == IC_N || g[j].cat == IC_H || g[j].cat == IC_SM || g[j].cat == IC_A)) j++;
    return j;
}

static void ind_sort(SG *g, int start, int end) {    /* stable, by position */
    for (int a = start + 1; a < end; a++) {
        SG t = g[a];
        int b = a;
        while (b > start && g[b - 1].pos > t.pos) { g[b] = g[b - 1]; b--; }
        g[b] = t;
    }
}

static void ind_initial(Sh *c, const u8 *ls, int sc, IndCfg *k, int start, int end, u32 virama_gid) {
    SG *g = c->g;
    if (!ic_consonant(&g[start]) && g[start].cat != IC_REPHA) return;
    int base = end, limit = start, has_reph = 0;
    int rphf = ls && ot_feature(c->tab, ls, 0x72706866u, (u16[1]){0}, 1);
    if (rphf && start + 3 <= end &&
        ((k->reph_mode == RM_IMPLICIT && !ic_joiner(&g[start + 2])) || (k->reph_mode == RM_EXPLICIT && g[start + 2].cat == IC_ZWJ))) {
        int gl[3] = {g[start].gid, g[start + 1].gid, g[start + 2].gid};
        if (g[start].cat == IC_RA && g[start + 1].cat == IC_H &&
            (sh_would(c->f, ls, 0x72706866u, gl, 2) || (k->reph_mode == RM_EXPLICIT && sh_would(c->f, ls, 0x72706866u, gl, 3)))) {
            limit += 2;
            while (limit < end && ic_joiner(&g[limit])) limit++;
            base = start;
            has_reph = 1;
        }
    } else if (k->reph_mode == RM_LOG && g[start].cat == IC_REPHA) {
        limit += 1;
        while (limit < end && ic_joiner(&g[limit])) limit++;
        base = start;
        has_reph = 1;
    }
    if (k->base_sinhala) {
        if (!has_reph) base = limit;
        for (int i = limit; i < end; i++)
            if (ic_consonant(&g[i])) {
                if (limit < i && g[i - 1].cat == IC_ZWJ) break;
                base = i;
            }
        for (int i = base + 1; i < end; i++) if (ic_consonant(&g[i])) g[i].pos = IP_BELOW_C;
    } else {
        int i = end, seen_below = 0;
        do {
            i--;
            if (ic_consonant(&g[i])) {
                if (g[i].pos != IP_BELOW_C && (g[i].pos != IP_POST_C || seen_below)) { base = i; break; }
                if (g[i].pos == IP_BELOW_C) seen_below = 1;
                base = i;
            } else if (start < i && g[i].cat == IC_ZWJ && g[i - 1].cat == IC_H) break;
        } while (i > limit);
    }
    if (has_reph && base == start && limit - base <= 2) has_reph = 0;
    for (int i = start; i < base; i++) if (g[i].pos > IP_PRE_C) g[i].pos = IP_PRE_C;
    if (base < end) g[base].pos = IP_BASE_C;
    for (int i = base + 1; i < end; i++)
        if (g[i].cat == IC_M) {
            for (int j = i + 1; j < end; j++) if (ic_consonant(&g[j])) { g[j].pos = IP_FINAL_C; break; }
            break;
        }
    if (has_reph) g[start].pos = IP_RA_TO_BECOME_REPH;
    {   /* the small things move with what they follow */
        int last = IP_START;
        for (int i = start; i < end; i++) {
            int kc = g[i].cat;
            if (kc == IC_ZWJ || kc == IC_ZWNJ || kc == IC_N || kc == IC_CM || kc == IC_H) {
                g[i].pos = (u8)last;
                if (kc == IC_H && g[i].pos == IP_PRE_M)
                    for (int j = i; j > start; j--) if (g[j - 1].pos != IP_PRE_M) { g[i].pos = g[j - 1].pos; break; }
            } else if (g[i].pos != IP_SMVD) last = g[i].pos;
        }
    }
    {   /* a post-base consonant takes what comes before it, since the last consonant or matra */
        int last = base;
        for (int i = base + 1; i < end; i++)
            if (ic_consonant(&g[i])) {
                for (int j = last + 1; j < i; j++) if (g[j].pos < IP_SMVD) g[j].pos = g[i].pos;
                last = i;
            } else if (g[i].cat == IC_M) last = i;
    }
    ind_sort(g, start, end);
    base = end;
    int first_l = end, last_l = end;
    for (int i = start; i < end; i++) {
        if (g[i].pos == IP_BASE_C) { base = i; break; }
        if (g[i].pos == IP_PRE_M) { if (first_l == end) first_l = i; last_l = i; }
    }
    if (first_l < last_l) {                          /* two pre-base matras: in their order */
        for (int a = first_l, b = last_l; a < b; a++, b--) { SG t = g[a]; g[a] = g[b]; g[b] = t; }
        int i = first_l;
        for (int j = i; j <= last_l; j++)
            if (g[j].cat == IC_M) { for (int a = i, b = j; a < b; a++, b--) { SG t = g[a]; g[a] = g[b]; g[b] = t; } i = j + 1; }
    }
    for (int i = start; i < end && g[i].pos == IP_RA_TO_BECOME_REPH; i++) g[i].mask |= M_RPHF;
    u32 pre = M_HALF | (k->blwf_post_only ? 0 : M_BLWF);
    for (int i = start; i < base; i++) g[i].mask |= pre;
    for (int i = base + 1; i < end; i++) g[i].mask |= M_BLWF | M_ABVF | M_PSTF;
    if (ls && ot_feature(c->tab, ls, 0x70726566u, (u16[1]){0}, 1) && base + 2 < end)
        for (int i = base + 1; i + 1 < end; i++) {
            int gl[2] = {g[i].gid, g[i + 1].gid};
            if (sh_would(c->f, ls, 0x70726566u, gl, 2)) { g[i].mask |= M_PREF; g[i + 1].mask |= M_PREF; break; }
        }
    for (int i = start + 1; i < end; i++)
        if (g[i].cat == IC_ZWNJ) {
            int j = i;
            do { j--; g[j].mask &= ~M_HALF; } while (j > start && !ic_consonant(&g[j]));
        }
    (void)virama_gid; (void)sc;
}

static void ind_final(Sh *c, int sc, IndCfg *k, int start, int end, u32 virama_gid) {
    SG *g = c->g;
    if (virama_gid)
        for (int i = start; i < end; i++)
            if ((u32)g[i].gid == virama_gid && (g[i].flags & GF_LIGATED) && (g[i].flags & GF_MULT)) { g[i].cat = IC_H; g[i].flags &= (u8)~(GF_LIGATED | GF_MULT); }
    int try_pref = 1, base;
    for (base = start; base < end; base++)
        if (g[base].pos >= IP_BASE_C) {
            if (try_pref && base + 1 < end)
                for (int i = base + 1; i < end; i++)
                    if (g[i].mask & M_PREF) {
                        if (!((g[i].flags & GF_SUBST) && (g[i].flags & GF_LIGATED) && !(g[i].flags & GF_MULT))) {
                            base = i;
                            while (base < end && ic_halant(&g[base])) base++;
                            if (base < end) g[base].pos = IP_BASE_C;
                            try_pref = 0;
                        }
                        break;
                    }
            if (sc == SC_MLYM)
                for (int i = base + 1; i < end; i++) {
                    while (i < end && ic_joiner(&g[i])) i++;
                    if (i == end || !ic_halant(&g[i])) break;
                    i++;
                    while (i < end && ic_joiner(&g[i])) i++;
                    if (i < end && ic_consonant(&g[i]) && g[i].pos == IP_BELOW_C) { base = i; g[base].pos = IP_BASE_C; }
                }
            if (start < base && g[base].pos > IP_BASE_C) base--;
            break;
        }
    if (base == end && start < base && g[base - 1].cat == IC_ZWJ && !(g[base - 1].flags & GF_LIGATED)) base--;
    if (base < end)
        while (start < base && !(g[base].flags & GF_LIGATED) && (g[base].cat == IC_N || g[base].cat == IC_H)) base--;

    /* the pre-base matra: after the last standalone halant before the base */
    if (start + 1 < end && start < base) {
        int new_pos = base == end ? base - 2 : base - 1;
        if (sc != SC_MLYM && sc != SC_TAML) {
        search:
            while (new_pos > start && !(ic_matra(&g[new_pos]) || ic_halant(&g[new_pos]))) new_pos--;
            if (ic_halant(&g[new_pos]) && g[new_pos].pos != IP_PRE_M) {
                if (new_pos + 1 < end && g[new_pos + 1].cat == IC_ZWJ && new_pos > start) { new_pos--; goto search; }
            } else new_pos = start;
        }
        if (start < new_pos && g[new_pos].pos != IP_PRE_M) {
            for (int i = new_pos; i > start; i--)
                if (g[i - 1].pos == IP_PRE_M) {
                    int old = i - 1;
                    if (old < base && base <= new_pos) base--;
                    SG t = g[old];
                    for (int q = old; q < new_pos; q++) g[q] = g[q + 1];
                    g[new_pos] = t;
                    new_pos--;
                }
        }
    }
    /* reph to its place */
    if (start + 1 < end && g[start].pos == IP_RA_TO_BECOME_REPH &&
        ((g[start].cat == IC_REPHA) ^ (((g[start].flags & GF_LIGATED) && !(g[start].flags & GF_MULT)) != 0))) {
        int np, rp = k->reph_pos;
        if (rp == RP_AFTER_POST) goto step5;
        np = start + 1;
        while (np < base && !ic_halant(&g[np])) np++;
        if (np < base && ic_halant(&g[np])) { if (np + 1 < base && ic_joiner(&g[np + 1])) np++; goto move; }
        if (rp == RP_AFTER_MAIN) {
            np = base;
            while (np + 1 < end && g[np + 1].pos <= IP_AFTER_MAIN) np++;
            if (np < end) goto move;
        }
        if (rp == RP_AFTER_SUB) {
            np = base;
            while (np + 1 < end && !(g[np + 1].pos == IP_POST_C || g[np + 1].pos == IP_AFTER_POST || g[np + 1].pos == IP_SMVD)) np++;
            if (np < end) goto move;
        }
    step5:
        np = start + 1;
        while (np < base && !ic_halant(&g[np])) np++;
        if (np < base && ic_halant(&g[np])) { if (np + 1 < base && ic_joiner(&g[np + 1])) np++; goto move; }
        np = end - 1;
        while (np > start && g[np].pos == IP_SMVD) np--;
        if (ic_halant(&g[np]))
            for (int i = base + 1; i < np; i++) if (g[i].cat == IC_M) np--;
    move: {
            SG t = g[start];
            for (int q = start; q < np; q++) g[q] = g[q + 1];
            g[np] = t;
            if (start < base && base <= np) base--;
        }
    }
    /* pre-base-reordering consonants */
    if (try_pref && base + 1 < end)
        for (int i = base + 1; i < end; i++)
            if (g[i].mask & M_PREF) {
                if ((g[i].flags & GF_LIGATED) && !(g[i].flags & GF_MULT)) {
                    int np = base;
                    if (sc != SC_MLYM && sc != SC_TAML)
                        while (np > start && !(ic_matra(&g[np - 1]) || ic_halant(&g[np - 1]))) np--;
                    if (np > start && ic_halant(&g[np - 1]) && np < end && ic_joiner(&g[np])) np++;
                    SG t = g[i];
                    for (int q = i; q > np; q--) g[q] = g[q - 1];
                    g[np] = t;
                    if (np <= base && base < i) base++;
                }
                break;
            }
    if (g[start].pos == IP_PRE_M && (start == 0 || !sh_is_mark(g[start - 1].cp))) g[start].mask |= M_IINIT;
}

static u8 ind_cons_pos(Font *f, const u8 *ls, int virama, int gid) {
    if (!virama) return IP_BASE_C;
    int a[2] = {virama, gid}, b[2] = {gid, virama};
    if (sh_would(f, ls, 0x626C7766u, a, 2) || sh_would(f, ls, 0x626C7766u, b, 2) ||
        sh_would(f, ls, 0x76617475u, a, 2) || sh_would(f, ls, 0x76617475u, b, 2)) return IP_BELOW_C;
    if (sh_would(f, ls, 0x70737466u, a, 2) || sh_would(f, ls, 0x70737466u, b, 2)) return IP_POST_C;
    if (sh_would(f, ls, 0x70726566u, a, 2) || sh_would(f, ls, 0x70726566u, b, 2)) return IP_POST_C;
    return IP_BASE_C;
}

static void sh_indic(Sh *c, const u8 *ls, int sc) {
    IndCfg k = ind_cfg(sc);
    SG *g = c->g;
    u32 virama = (u32)font_glyph(c->f, k.virama);
    for (int i = 0; i < c->n; i++) {
        ind_props(sc, g[i].cp, &g[i].cat, &g[i].pos);
        if (g[i].pos == IP_BASE_C && (g[i].cat == IC_C || g[i].cat == IC_RA)) g[i].pos = ind_cons_pos(c->f, ls, (int)virama, g[i].gid);
    }
    int s = 0, syl = 1;
    while (s < c->n) {
        int e = ind_syllable(g, c->n, s);
        if (e <= s) e = s + 1;
        for (int i = s; i < e; i++) g[i].syl = (u8)syl;
        syl++;
        s = e;
    }
    c->per_syl = 1;
    c->auto_zwj = 0;
    sh_stage(c, ls, F_PRE, 2);
    for (s = 0; s < c->n;) {                         /* initial reordering, each syllable */
        int e = s;
        while (e < c->n && g[e].syl == g[s].syl) e++;
        ind_initial(c, ls, sc, &k, s, e, virama);
        s = e;
    }
    static const Feat basic[] = {{0x6E756B74u, M_GLOBAL}, {0x616B686Eu, M_GLOBAL}, {0x72706866u, M_RPHF}, {0x726B7266u, M_GLOBAL},
                                 {0x70726566u, M_PREF}, {0x626C7766u, M_BLWF}, {0x61627666u, M_ABVF}, {0x68616C66u, M_HALF},
                                 {0x70737466u, M_PSTF}, {0x76617475u, M_GLOBAL}, {0x636A6374u, M_GLOBAL}};
    for (int f = 0; f < 11; f++) sh_stage(c, ls, &basic[f], 1);
    for (s = 0; s < c->n;) {                         /* final reordering */
        int e = s;
        while (e < c->n && g[e].syl == g[s].syl) e++;
        ind_final(c, sc, &k, s, e, virama);
        s = e;
    }
    static const Feat other[] = {{0x696E6974u, M_IINIT}, {0x70726573u, M_GLOBAL}, {0x61627673u, M_GLOBAL}, {0x626C7773u, M_GLOBAL},
                                 {0x70737473u, M_GLOBAL}, {0x68616C6Eu, M_GLOBAL}, {0x63616C74u, M_GLOBAL}, {0x636C6967u, M_GLOBAL},
                                 {0x726C6967u, M_GLOBAL}};
    c->auto_zwj = 0;
    sh_stage(c, ls, other, 9);
}

/* ---------------------------------------------------------------- Khmer */
enum { KC_X, KC_C, KC_V, KC_COENG, KC_RA, KC_VPRE, KC_DEP };
static int khm_cat(u32 u) {
    if (u == 0x179A) return KC_RA;
    if ((u >= 0x1780 && u <= 0x17A2)) return KC_C;
    if (u >= 0x17A3 && u <= 0x17B3) return KC_V;
    if (u == 0x17D2) return KC_COENG;
    if (u >= 0x17C1 && u <= 0x17C3) return KC_VPRE;
    if ((u >= 0x17B4 && u <= 0x17D1) || u == 0x17D3 || u == 0x17DD || u == 0x200C || u == 0x200D) return KC_DEP;
    return KC_X;
}
static void sh_khmer(Sh *c, const u8 *ls) {
    SG *g = c->g;
    for (int i = 0; i < c->n; i++) g[i].cat = (u8)khm_cat(g[i].cp);
    int s = 0, syl = 1;
    while (s < c->n) {
        int e = s + 1;
        if (g[s].cat == KC_C || g[s].cat == KC_RA || g[s].cat == KC_V)
            for (;;) {
                if (e + 1 < c->n && g[e].cat == KC_COENG && (g[e + 1].cat == KC_C || g[e + 1].cat == KC_RA || g[e + 1].cat == KC_V)) { e += 2; continue; }
                if (e < c->n && (g[e].cat == KC_DEP || g[e].cat == KC_VPRE || g[e].cat == KC_COENG)) { e++; continue; }
                break;
            }
        for (int i = s; i < e; i++) g[i].syl = (u8)syl;
        /* reorder: coeng ro to the front (pref), the pre-base vowels before everything */
        for (int i = s + 1; i < e; i++) g[i].mask |= M_BLWF | M_ABVF | M_PSTF;
        int ncoeng = 0;
        for (int i = s + 1; i < e; i++) {
            if (g[i].cat == KC_COENG && ncoeng <= 2 && i + 1 < e) {
                ncoeng++;
                if (g[i + 1].cat == KC_RA) {
                    g[i].mask |= M_PREF; g[i + 1].mask |= M_PREF;
                    SG t0 = g[i], t1 = g[i + 1];
                    for (int q = i - 1; q >= s; q--) g[q + 2] = g[q];
                    g[s] = t0; g[s + 1] = t1;
                    for (int q = i + 2; q < e; q++) g[q].mask |= M_CFAR;
                    ncoeng = 3;
                }
            } else if (g[i].cat == KC_VPRE) {
                SG t = g[i];
                for (int q = i - 1; q >= s; q--) g[q + 1] = g[q];
                g[s] = t;
            }
        }
        syl++;
        s = e;
    }
    c->per_syl = 1;
    c->auto_zwj = 0;
    sh_stage(c, ls, F_PRE, 2);
    static const Feat basic[] = {{0x70726566u, M_PREF}, {0x626C7766u, M_BLWF}, {0x61627666u, M_ABVF}, {0x70737466u, M_PSTF}, {0x63666172u, M_CFAR}};
    sh_stage(c, ls, basic, 5);
    static const Feat other[] = {{0x70726573u, M_GLOBAL}, {0x61627673u, M_GLOBAL}, {0x626C7773u, M_GLOBAL}, {0x70737473u, M_GLOBAL},
                                 {0x636C6967u, M_GLOBAL}, {0x63616C74u, M_GLOBAL}, {0x726C6967u, M_GLOBAL}};
    sh_stage(c, ls, other, 7);
}

/* ---------------------------------------------------------------- Myanmar */
enum { MC_X, MC_C, MC_RA, MC_IV, MC_H, MC_AS, MC_MR, MC_MY, MC_MW, MC_MH, MC_VPRE, MC_VABV, MC_VBLW, MC_VPST, MC_A, MC_DB, MC_SM, MC_PT, MC_VS };
enum { MP_START, MP_PRE_M, MP_PRE_C, MP_BASE_C, MP_AFTER_MAIN, MP_BEFORE_SUB, MP_BELOW_C, MP_AFTER_SUB, MP_END };
static int mym_cat(u32 u) {
    if (u == 0x1004 || u == 0x101B || u == 0x105A) return MC_RA;
    if ((u >= 0x1000 && u <= 0x1021) || u == 0x103F || (u >= 0x1050 && u <= 0x1055) || (u >= 0x105A && u <= 0x105D) || u == 0x1061 ||
        u == 0x1065 || u == 0x1066 || (u >= 0x106E && u <= 0x1070) || (u >= 0x1075 && u <= 0x1081) || u == 0x108E || u == 0x25CC || u == 0xA0) return MC_C;
    if (u >= 0x1022 && u <= 0x102A) return MC_IV;
    if (u == 0x1039) return MC_H;
    if (u == 0x103A) return MC_AS;
    if (u == 0x103C) return MC_MR;
    if (u == 0x103B || u == 0x105E || u == 0x105F) return MC_MY;
    if (u == 0x103D || u == 0x1082 || u == 0x1060) return MC_MW;
    if (u == 0x103E) return MC_MH;
    if (u == 0x1031 || u == 0x1084) return MC_VPRE;
    if (u == 0x102D || u == 0x102E || u == 0x1032 || u == 0x1033 || u == 0x1034 || u == 0x1035 || (u >= 0x1071 && u <= 0x1074) || u == 0x1085 || u == 0x1086 || u == 0x109D) return MC_VABV;
    if (u == 0x102F || u == 0x1030 || u == 0x1058 || u == 0x1059) return MC_VBLW;
    if (u == 0x102B || u == 0x102C || u == 0x1056 || u == 0x1057 || u == 0x1062 || u == 0x1067 || u == 0x1068 || u == 0x1083 || (u >= 0x109A && u <= 0x109C)) return MC_VPST;
    if (u == 0x1036) return MC_A;
    if (u == 0x1037) return MC_DB;
    if (u == 0x1038) return MC_SM;
    if (u == 0x1063 || u == 0x1064 || (u >= 0x1069 && u <= 0x106D) || (u >= 0x1087 && u <= 0x108D) || u == 0x108F) return MC_PT;
    if (u >= 0xFE00 && u <= 0xFE0F) return MC_VS;
    return MC_X;
}
static int mym_dep(int k) { return k >= MC_H && k <= MC_VS && k != MC_RA; }
static void sh_myanmar(Sh *c, const u8 *ls) {
    SG *g = c->g;
    for (int i = 0; i < c->n; i++) g[i].cat = (u8)mym_cat(g[i].cp);
    int s = 0, syl = 1;
    while (s < c->n) {
        int e = s + 1;
        if (g[s].cat == MC_C || g[s].cat == MC_RA || g[s].cat == MC_IV) {
            if (g[s].cat == MC_RA && e + 2 < c->n && g[e].cat == MC_AS && g[e + 1].cat == MC_H) e += 2;   /* kinzi, then its consonant */
            if (e > s + 1 && e < c->n && (g[e].cat == MC_C || g[e].cat == MC_RA)) e++;
            for (;;) {
                if (e + 1 < c->n && g[e].cat == MC_H && (g[e + 1].cat == MC_C || g[e + 1].cat == MC_RA)) { e += 2; continue; }
                if (e < c->n && mym_dep(g[e].cat)) { e++; continue; }
                if (e < c->n && (g[e].cp == 0x200C || g[e].cp == 0x200D)) { e++; continue; }
                break;
            }
        }
        for (int i = s; i < e; i++) g[i].syl = (u8)syl;
        int base = e, limit = s, reph = 0;
        if (s + 3 <= e && g[s].cat == MC_RA && g[s + 1].cat == MC_AS && g[s + 2].cat == MC_H) { limit += 3; base = s; reph = 1; }
        if (!reph) base = limit;
        for (int i = limit; i < e; i++) if (g[i].cat == MC_C || g[i].cat == MC_RA || g[i].cat == MC_IV) { base = i; break; }
        int i = s;
        for (; i < s + (reph ? 3 : 0); i++) g[i].pos = MP_AFTER_MAIN;
        for (; i < base; i++) g[i].pos = MP_PRE_C;
        if (i < e) { g[i].pos = MP_BASE_C; i++; }
        int p = MP_AFTER_MAIN;
        for (; i < e; i++) {
            int k = g[i].cat;
            if (k == MC_MR) { g[i].pos = MP_PRE_C; continue; }
            if (k == MC_VPRE) { g[i].pos = MP_PRE_M; continue; }
            if (k == MC_VS) { g[i].pos = g[i - 1].pos; continue; }
            if (p == MP_AFTER_MAIN && k == MC_VBLW) { p = MP_BELOW_C; g[i].pos = (u8)p; continue; }
            if (p == MP_BELOW_C && k == MC_A) { g[i].pos = MP_BEFORE_SUB; continue; }
            if (p == MP_BELOW_C && k == MC_VBLW) { g[i].pos = (u8)p; continue; }
            if (p == MP_BELOW_C && k != MC_A) { p = MP_AFTER_SUB; g[i].pos = (u8)p; continue; }
            g[i].pos = (u8)p;
        }
        if (e - s > 1) ind_sort(g, s, e);
        syl++;
        s = e;
    }
    c->per_syl = 1;
    c->auto_zwj = 0;
    sh_stage(c, ls, F_PRE, 2);
    static const Feat basic[] = {{0x72706866u, M_GLOBAL}, {0x70726566u, M_GLOBAL}, {0x626C7766u, M_GLOBAL}, {0x70737466u, M_GLOBAL}};
    for (int f = 0; f < 4; f++) sh_stage(c, ls, &basic[f], 1);
    static const Feat other[] = {{0x70726573u, M_GLOBAL}, {0x61627673u, M_GLOBAL}, {0x626C7773u, M_GLOBAL}, {0x70737473u, M_GLOBAL},
                                 {0x636C6967u, M_GLOBAL}, {0x63616C74u, M_GLOBAL}, {0x726C6967u, M_GLOBAL}};
    sh_stage(c, ls, other, 7);
}

/* ---------------------------------------------------------------- the plain way, and Arabic's stages */
static void sh_default(Sh *c, const u8 *ls, int sc) {
    c->per_syl = 0;
    c->auto_zwj = 1;
    sh_stage(c, ls, F_PRE, 2);
    if (sc == SC_ARABIC) {
        sh_arabic(c);
        c->auto_zwj = 0;
        static const Feat forms[] = {{0x69736F6Cu, M_ISOL}, {0x66696E61u, M_FINA}, {0x66696E32u, M_FINA}, {0x66696E33u, M_FINA},
                                     {0x6D656469u, M_MEDI}, {0x6D656432u, M_MEDI}, {0x696E6974u, M_INIT}};
        for (int f = 0; f < 7; f++) sh_stage(c, ls, &forms[f], 1);
        static const Feat r1[] = {{0x726C6967u, M_GLOBAL}}, r2[] = {{0x72636C74u, M_GLOBAL}, {0x63616C74u, M_GLOBAL}},
                          r3[] = {{0x6C696761u, M_GLOBAL}, {0x636C6967u, M_GLOBAL}, {0x6D736574u, M_GLOBAL}};
        sh_stage(c, ls, r1, 1);
        sh_stage(c, ls, r2, 2);
        sh_stage(c, ls, r3, 3);
        return;
    }
    sh_stage(c, ls, F_DEFAULT, 5);
}

static void sh_script_tags(int sc, u32 *t) {        /* the OpenType script tags, best first, ended by 0 */
    static const u32 tags[][3] = {
        [SC_LATIN] = {0x6C61746Eu}, [SC_GREEK] = {0x6772656Bu}, [SC_CYRILLIC] = {0x6379726Cu}, [SC_ARMENIAN] = {0x61726D6Eu},
        [SC_HEBREW] = {0x68656272u}, [SC_ARABIC] = {0x61726162u}, [SC_DEVA] = {0x64657632u, 0x64657661u}, [SC_BENG] = {0x626E6732u, 0x62656E67u},
        [SC_GURU] = {0x67757232u, 0x67757275u}, [SC_GUJR] = {0x676A7232u, 0x67756A72u}, [SC_ORYA] = {0x6F727932u, 0x6F727961u},
        [SC_TAML] = {0x746D6C32u, 0x74616D6Cu}, [SC_TELU] = {0x74656C32u, 0x74656C75u}, [SC_KNDA] = {0x6B6E6432u, 0x6B6E6461u},
        [SC_MLYM] = {0x6D6C6D32u, 0x6D6C796Du}, [SC_SINH] = {0x73696E68u}, [SC_THAI] = {0x74686169u}, [SC_LAO] = {0x6C616F20u},
        [SC_MYMR] = {0x6D796D32u, 0x6D796D72u}, [SC_GEOR] = {0x67656F72u}, [SC_ETHI] = {0x65746869u}, [SC_KHMR] = {0x6B686D72u},
        [SC_HANGUL] = {0x68616E67u}, [SC_KANA] = {0x6B616E61u}, [SC_HAN] = {0x68616E69u}};
    int k = 0;
    if (sc > 0 && sc < (int)(sizeof tags / sizeof tags[0])) for (int i = 0; i < 3 && tags[sc][i]; i++) t[k++] = tags[sc][i];
    t[k++] = 0x44464C54u;                           /* DFLT */
    t[k++] = 0x6C61746Eu;
    t[k] = 0;
}

static u32 tx_lang_tag;                              /* the OpenType language of the text (text_language) */
static int tx_dir;                                   /* text_direction */

/* one run (one font, one script, one direction) shaped: its glyphs into g, n of them */
static int sh_run_shape(Font *f, int sc, int rtl, const u32 *cp, const int *cl, int n, SG *g, int cap) {
    Sh c = {0};
    c.f = f; c.g = g; c.rtl = rtl;
    int m = 0;
    for (int i = 0; i < n && m < cap - 4; i++) {
        u32 parts[3];
        int np = SC_INDIC(sc) || sc == SC_KHMR ? sh_decompose(cp[i], parts) : 0;
        if (!np) { parts[0] = cp[i]; np = 1; }
        if ((sc == SC_THAI || sc == SC_LAO) && (cp[i] | 0x80) == 0xEB3) {   /* sara am: nikhahit (before the tone marks), sara aa */
            u32 nik = cp[i] == 0xE33 ? 0xE4D : 0xECD, aa = cp[i] == 0xE33 ? 0xE32 : 0xEB2;
            int at = m;
            while (at > 0) {
                u32 p = g[at - 1].cp & ~0x80u;
                if ((p >= 0xE34 && p <= 0xE37) || (p >= 0xE47 && p <= 0xE4E) || p == 0xE31 || p == 0xE3B) at--; else break;
            }
            for (int q = m; q > at; q--) g[q] = g[q - 1];
            mem_set(&g[at], 0, sizeof g[at]);
            g[at].cp = nik; g[at].cluster = cl[i];
            m++;
            parts[0] = aa; np = 1;
        }
        for (int k = 0; k < np; k++) {
            SG *s = &g[m++];
            mem_set(s, 0, sizeof *s);
            s->cp = parts[k]; s->cluster = cl[i];
        }
    }
    for (int i = 0; i < m; i++) {
        SG *s = &g[i];
        s->mask = M_GLOBAL;
        s->attach = -1;
        s->gid = font_glyph(f, s->cp);
        s->ign = s->cp == 0x200D ? 1 : s->cp == 0x200C ? 2 : sh_ignorable(s->cp) ? 3 : 0;
        s->cls = (u8)sh_class(f, s->gid, s->cp);
    }
    c.n = m;
    Font *bf = f->base;
    u32 tags[6];
    sh_script_tags(sc, tags);
    const u8 *gsub = bf->gsub ? bf->b + bf->gsub : 0, *gpos = bf->gpos ? bf->b + bf->gpos : 0;
    const u8 *ls = ot_langsys(gsub, tags, tx_lang_tag);
    c.tab = gsub;
    c.gpos = 0;
    if (gsub) {
        if (SC_INDIC(sc)) sh_indic(&c, ls, sc);
        else if (sc == SC_KHMR) sh_khmer(&c, ls);
        else if (sc == SC_MYMR) sh_myanmar(&c, ls);
        else sh_default(&c, ls, sc);
    }
    for (int i = 0; i < c.n; i++) {
        SG *s = &g[i];
        s->xadv = s->ign ? 0 : (i32)tx_advance(f, s->gid);
        s->xoff = s->yoff = 0;
        s->attach = -1; s->atype = 0;
    }
    if (gpos) {
        c.tab = gpos;
        c.gpos = 1;
        c.per_syl = 0;
        c.auto_zwj = c.auto_zwnj = 1;
        sh_stage(&c, ot_langsys(gpos, tags, tx_lang_tag), F_POS, 7);
    } else if (!SC_INDIC(sc)) {
        for (int i = 0; i + 1 < c.n; i++) g[i].xadv += (i32)tx_kern_units(f, g[i].gid, g[i + 1].gid);
    }
    if (!(SC_INDIC(sc) || sc == SC_KHMR || sc == SC_MYMR))   /* marks take no room of their own */
        for (int i = 0; i < c.n; i++) if (g[i].cls == 3) g[i].xadv = 0;
    return c.n;
}

/* ---------------------------------------------------------------- a whole string: runs, their shapes, their order */
typedef struct { Font *f; i32 gid; f32 x, y; } TxPos;   /* a glyph and where its origin is (pixels from the pen, on the baseline; y down) */

static Font *sh_font_for(Font *f, u32 c) {           /* the first in the chain that has the letter */
    for (Font *k = f; k; k = k->next) if (font_glyph(k, c)) return k;
    return f;
}

static int sh_layout(Font *f0, f32 px, const char *s, f32 track, TxPos *out, int cap, f32 *width) {
    static u32 cp[SH_CAP];
    static int cl[SH_CAP], sc[SH_CAP];
    static u8 lv[SH_CAP];
    static Font *fo[SH_CAP];
    static SG g[SH_CAP * 2];
    int n = 0, rtl_any = 0;
    while (*s && n < SH_CAP) {
        u32 c = tx_utf8(&s);
        if (c == '\n' || c == '\r') c = ' ';
        cp[n] = c;
        cl[n] = n;
        u8 b = sh_bidi(c);
        if (b == BD_R || b == BD_AL || b == BD_AN) rtl_any = 1;
        n++;
    }
    if (!n) { *width = 0; return 0; }
    /* direction */
    int base = tx_dir == 2 ? 1 : 0;
    if (tx_dir == 0)
        for (int i = 0; i < n; i++) { u8 b = sh_bidi(cp[i]); if (b == BD_L) break; if (b == BD_R || b == BD_AL) { base = 1; break; } }
    if (rtl_any || base) sh_bidi_levels(cp, n, base, lv);
    else mem_set(lv, 0, (usize)n);
    for (int i = 0; i < n; i++) if (lv[i] & 1) cp[i] = sh_mirror(cp[i]);
    /* script: the neutral letters take their neighbour's */
    for (int i = 0; i < n; i++) sc[i] = sh_script(cp[i]);
    int last = -1;
    for (int i = 0; i < n; i++) {
        if (sc[i] == SC_COMMON || sc[i] == SC_INHERITED) { if (last >= 0 && (sc[i] == SC_INHERITED || lv[i] == lv[i - 1])) sc[i] = last; }
        else last = sc[i];
    }
    for (int i = n - 1, next = -1; i >= 0; i--) {
        if (sc[i] == SC_COMMON || sc[i] == SC_INHERITED) { if (next >= 0) sc[i] = next; }
        else next = sc[i];
    }
    /* font: the first in the chain with the letter; marks and joiners stay with their letter's, neutrals too if it has them */
    for (int i = 0; i < n; i++) {
        u32 c = cp[i];
        if (i && (sh_is_mark(c) || sh_ignorable(c) || (sh_script(c) == SC_COMMON && font_glyph(fo[i - 1], c)) ||
                  (SC_INDIC(sc[i]) && sc[i] == sc[i - 1] && (c == 0xA0 || c == 0x25CC)))) fo[i] = fo[i - 1];
        else fo[i] = sh_font_for(f0, c);
    }
    /* runs, shaped one by one in logical order */
    typedef struct { int start, n, lv; Font *f; } Run;
    static Run runs[SH_CAP];
    int nr = 0, ng = 0;
    for (int i = 0; i < n;) {
        int j = i + 1;
        while (j < n && fo[j] == fo[i] && sc[j] == sc[i] && lv[j] == lv[i]) j++;
        int simple = !(sc[i] == SC_ARABIC || sc[i] == SC_HEBREW || SC_INDIC(sc[i]) || sc[i] == SC_THAI || sc[i] == SC_LAO ||
                       sc[i] == SC_MYMR || sc[i] == SC_KHMR);
        int k = sh_run_shape(fo[i], simple ? SC_LATIN : sc[i], lv[i] & 1, cp + i, cl + i, j - i, g + ng, SH_CAP * 2 - ng);
        if (simple && track != 0) for (int q = 0; q < k; q++) if (!g[ng + q].ign && g[ng + q].cls != 3) g[ng + q].xadv += (i32)(track * fo[i]->upem / px);
        for (int q = 0; q < k; q++) if (g[ng + q].attach >= 0) g[ng + q].attach = (i16)(g[ng + q].attach + ng);
        runs[nr].start = ng; runs[nr].n = k; runs[nr].lv = lv[i]; runs[nr].f = fo[i];
        for (int q = 0; q < k; q++) g[ng + q].syl = (u8)0;
        nr++;
        ng += k;
        i = j;
    }
    /* the runs' visual order (L2): from the highest level down, reverse each stretch at or above it */
    static int order[SH_CAP];
    for (int r = 0; r < nr; r++) order[r] = r;
    int maxl = 0, minodd = 99;
    for (int r = 0; r < nr; r++) { if (runs[r].lv > maxl) maxl = runs[r].lv; if ((runs[r].lv & 1) && runs[r].lv < minodd) minodd = runs[r].lv; }
    for (int L = maxl; L >= minodd && L > 0; L--)
        for (int a = 0; a < nr;) {
            if (runs[order[a]].lv < L) { a++; continue; }
            int b = a;
            while (b < nr && runs[order[b]].lv >= L) b++;
            for (int x = a, y = b - 1; x < y; x++, y--) { int t = order[x]; order[x] = order[y]; order[y] = t; }
            a = b;
        }
    /* positions: the pen over the glyphs in visual order; a mark or a cursive glyph from what it hangs on */
    static f32 gx[SH_CAP * 2], gy[SH_CAP * 2];
    static int vis[SH_CAP * 2];
    int nv = 0;
    for (int r = 0; r < nr; r++) {
        Run *R = &runs[order[r]];
        for (int q = 0; q < R->n; q++) vis[nv++] = R->start + ((R->lv & 1) ? R->n - 1 - q : q);
    }
    static Font *gf[SH_CAP * 2];                     /* each glyph's font: its run's */
    for (int r = 0; r < nr; r++) for (int q = 0; q < runs[r].n; q++) gf[runs[r].start + q] = runs[r].f;
    f32 pen = 0;
    for (int v = 0; v < nv; v++) {
        int i = vis[v];
        f32 k = px / (f32)gf[i]->upem;
        gx[i] = pen + g[i].xoff * k;
        gy[i] = -g[i].yoff * k;
        pen += g[i].xadv * k;
    }
    for (int i = 0; i < ng; i++) {                   /* attachments, in logical order (what one hangs on comes first) */
        if (g[i].attach < 0) continue;
        int j = g[i].attach;
        f32 k = px / (f32)gf[i]->upem;
        if (g[i].atype == 1) { gx[i] = gx[j] + g[i].xoff * k; gy[i] = gy[j] - g[i].yoff * k; }
        else gy[i] = gy[j] - g[i].yoff * k;
    }
    int m = 0;
    for (int v = 0; v < nv && m < cap; v++) {
        int i = vis[v];
        if (g[i].ign) continue;
        out[m].f = gf[i]; out[m].gid = g[i].gid; out[m].x = gx[i]; out[m].y = gy[i];
        m++;
    }
    *width = pen;
    return m;
}

/* ---------------------------------------------------------------- shaped strings kept */
#define TX_LCACHE 512
typedef struct { const Font *f; u32 hash; i32 pk, tk; u8 dir; u32 lang; char *str; usize slen; TxPos *pos; int n; f32 w; } TxLay;
static TxLay tx_lc[TX_LCACHE];

static int tx_same(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static u32 tx_hash(const char *s, usize *len) {
    u32 h = 2166136261u;
    usize n = 0;
    for (; s[n]; n++) h = (h ^ (u8)s[n]) * 16777619u;
    *len = n;
    return h;
}

/* s laid out with f (and its chain) at px: its glyphs and the width; kept for the next time */
static const TxPos *tx_lay(Font *f, f32 px, const char *s, f32 track, int *count, f32 *width) {
    usize len;
    u32 h = tx_hash(s, &len);
    i32 pk = (i32)(px * 8 + 0.5f), tk = (i32)(track * 8 + (track < 0 ? -0.5f : 0.5f));
    u32 slot = (h ^ (u32)pk * 2654435761u ^ (u32)(usize)f ^ (u32)tk * 40503u ^ (u32)tx_dir * 977u ^ tx_lang_tag) & (TX_LCACHE - 1);
    for (int probe = 0; probe < 4; probe++) {
        TxLay *L = &tx_lc[(slot + (u32)probe) & (TX_LCACHE - 1)];
        if (L->f == f && L->hash == h && L->pk == pk && L->tk == tk && L->dir == tx_dir && L->lang == tx_lang_tag && L->slen == len &&
            tx_same(L->str, s)) { *count = L->n; *width = L->w; return L->pos; }
    }
    static TxPos tmp[SH_CAP * 2];
    f32 w = 0;
    int n = sh_layout(f, px, s, track, tmp, SH_CAP * 2, &w);
    static u32 victim;
    TxLay *L = &tx_lc[(slot + (victim++ & 3)) & (TX_LCACHE - 1)];
    if (L->str) plat_free(L->str, L->slen + 1);
    if (L->pos) plat_free(L->pos, sizeof(TxPos) * (usize)(L->n ? L->n : 1));
    L->f = f; L->hash = h; L->pk = pk; L->tk = tk; L->dir = (u8)tx_dir; L->lang = tx_lang_tag; L->slen = len;
    L->str = plat_alloc(len + 1);
    mem_copy(L->str, s, len + 1);
    L->pos = plat_alloc(sizeof(TxPos) * (usize)(n ? n : 1));
    mem_copy(L->pos, tmp, sizeof(TxPos) * (usize)n);
    L->n = n; L->w = w;
    *count = n; *width = w;
    return L->pos;
}
