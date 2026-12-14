/**
 * HangulText.h - Hangul syllable arithmetic for the Korean build.
 *
 * Two features need it, and both are about TYPING Korean rather than storing it:
 *
 *  1. THE ON-SCREEN KEYBOARD'S 두벌식 COMPOSITION. PKSE draws its own keyboard, and before this it
 *     had no input method -- Korean meant handing the text to the console's keyboard, which owns the
 *     whole screen, so a search could no longer filter its list while the query was being typed.
 *     composeHangulJamo() and decomposeHangulOneStep() are the whole automaton: a jamo either joins
 *     the syllable before the caret or starts a new one, and backspace takes a syllable apart one
 *     jamo at a time, exactly as the console's own keyboard and every Korean phone keyboard do.
 *
 *  2. THE LIST SEARCH'S 초성 (INITIAL-CONSONANT) MATCHING. With the name tables in Korean, a
 *     search has to accept what a Korean player actually types: "ㅍㅋㅊ" for 피카츄, and a query
 *     whose last syllable is still being composed ("핔" on the way to "피카"). hangulSearchContains()
 *     is that rule; ASCII still matches case-insensitively, so a query in English keeps working.
 *
 *  3. KOREAN PARTICLES (조사). A message that names a Pokemon, a place or a file has to pick 을 or 를,
 *     은 or 는, 이 or 가 by how the name ENDS -- 피카츄를 but 리자몽을. koreanParticleFor() reads the
 *     name's last syllable (or digit, or letter, as Korean reads it aloud) and answers the one that
 *     agrees, so the translated messages read as written Korean rather than "피카츄을(를)".
 *
 * Everything works in UTF-16 code units. Every Hangul syllable and compatibility jamo is in the BMP,
 * so a unit IS a character for everything this file looks at, and Utils::utf8ToUtf16 is the one
 * conversion the callers need.
 *
 * Header-only, like Gen3Text.h and Gen4Text.h: pure tables and small pure functions, with no PKSE
 * type in sight, so the host harnesses pick it up without a build-list change.
 */
#ifndef UTILS_HANGULTEXT_H
#define UTILS_HANGULTEXT_H

#include <cstddef>
#include <cstdint>
#include <string>

#include "Utils/StringHelpers.h" // utf8ToUtf16 -- the particle helpers take the UTF-8 every message is built in

namespace Utils
{
    inline constexpr char16_t HANGUL_SYLLABLE_FIRST = 0xAC00; // 가
    inline constexpr char16_t HANGUL_SYLLABLE_LAST = 0xD7A3;  // 힣
    inline constexpr char16_t HANGUL_CONSONANT_JAMO_FIRST = 0x3131; // ㄱ
    inline constexpr char16_t HANGUL_CONSONANT_JAMO_LAST = 0x314E;  // ㅎ
    inline constexpr char16_t HANGUL_VOWEL_JAMO_FIRST = 0x314F;     // ㅏ
    inline constexpr char16_t HANGUL_VOWEL_JAMO_LAST = 0x3163;      // ㅣ

    inline constexpr int HANGUL_INITIAL_COUNT = 19;
    inline constexpr int HANGUL_MEDIAL_COUNT = 21;
    inline constexpr int HANGUL_FINAL_COUNT = 28;

    /// The compatibility jamo -- what the keyboard's keys type and what a 초성 query is made of --
    /// in the order the Unicode syllable formula indexes each position. Index 0 of the finals is
    /// "no final consonant", which is why it holds 0 rather than a jamo.
    inline constexpr char16_t HANGUL_INITIAL_JAMO[HANGUL_INITIAL_COUNT] = {
        u'ㄱ', u'ㄲ', u'ㄴ', u'ㄷ', u'ㄸ', u'ㄹ', u'ㅁ', u'ㅂ', u'ㅃ', u'ㅅ',
        u'ㅆ', u'ㅇ', u'ㅈ', u'ㅉ', u'ㅊ', u'ㅋ', u'ㅌ', u'ㅍ', u'ㅎ'};
    inline constexpr char16_t HANGUL_MEDIAL_JAMO[HANGUL_MEDIAL_COUNT] = {
        u'ㅏ', u'ㅐ', u'ㅑ', u'ㅒ', u'ㅓ', u'ㅔ', u'ㅕ', u'ㅖ', u'ㅗ', u'ㅘ', u'ㅙ',
        u'ㅚ', u'ㅛ', u'ㅜ', u'ㅝ', u'ㅞ', u'ㅟ', u'ㅠ', u'ㅡ', u'ㅢ', u'ㅣ'};
    inline constexpr char16_t HANGUL_FINAL_JAMO[HANGUL_FINAL_COUNT] = {
        0, u'ㄱ', u'ㄲ', u'ㄳ', u'ㄴ', u'ㄵ', u'ㄶ', u'ㄷ', u'ㄹ', u'ㄺ', u'ㄻ', u'ㄼ', u'ㄽ', u'ㄾ',
        u'ㄿ', u'ㅀ', u'ㅁ', u'ㅂ', u'ㅄ', u'ㅅ', u'ㅆ', u'ㅇ', u'ㅈ', u'ㅊ', u'ㅋ', u'ㅌ', u'ㅍ', u'ㅎ'};

    /// Two jamo that 두벌식 typing joins into one: ㅗ+ㅏ is ㅘ in a vowel, ㄹ+ㄱ is ㄺ in a final.
    struct HangulJamoPair
    {
        char16_t firstJamo;
        char16_t secondJamo;
        char16_t combinedJamo;
    };

    inline constexpr HangulJamoPair HANGUL_COMPOUND_MEDIALS[] = {
        {u'ㅗ', u'ㅏ', u'ㅘ'}, {u'ㅗ', u'ㅐ', u'ㅙ'}, {u'ㅗ', u'ㅣ', u'ㅚ'}, {u'ㅜ', u'ㅓ', u'ㅝ'},
        {u'ㅜ', u'ㅔ', u'ㅞ'}, {u'ㅜ', u'ㅣ', u'ㅟ'}, {u'ㅡ', u'ㅣ', u'ㅢ'}};
    inline constexpr HangulJamoPair HANGUL_COMPOUND_FINALS[] = {
        {u'ㄱ', u'ㅅ', u'ㄳ'}, {u'ㄴ', u'ㅈ', u'ㄵ'}, {u'ㄴ', u'ㅎ', u'ㄶ'}, {u'ㄹ', u'ㄱ', u'ㄺ'},
        {u'ㄹ', u'ㅁ', u'ㄻ'}, {u'ㄹ', u'ㅂ', u'ㄼ'}, {u'ㄹ', u'ㅅ', u'ㄽ'}, {u'ㄹ', u'ㅌ', u'ㄾ'},
        {u'ㄹ', u'ㅍ', u'ㄿ'}, {u'ㄹ', u'ㅎ', u'ㅀ'}, {u'ㅂ', u'ㅅ', u'ㅄ'}};

    /// One syllable taken apart. -1 in initialIndex marks "not a syllable".
    struct HangulSyllableParts
    {
        int initialIndex = -1;
        int medialIndex = -1;
        int finalIndex = 0;
    };

    inline bool isHangulSyllable(char16_t character) noexcept
    {
        return character >= HANGUL_SYLLABLE_FIRST && character <= HANGUL_SYLLABLE_LAST;
    }

    inline bool isHangulConsonantJamo(char16_t character) noexcept
    {
        return character >= HANGUL_CONSONANT_JAMO_FIRST && character <= HANGUL_CONSONANT_JAMO_LAST;
    }

    inline bool isHangulVowelJamo(char16_t character) noexcept
    {
        return character >= HANGUL_VOWEL_JAMO_FIRST && character <= HANGUL_VOWEL_JAMO_LAST;
    }

    inline bool isHangulJamo(char16_t character) noexcept
    {
        return isHangulConsonantJamo(character) || isHangulVowelJamo(character);
    }

    /// Position of `jamo` in one of the three tables above, or -1.
    template <size_t TableLength>
    inline int hangulJamoIndex(const char16_t (&jamoTable)[TableLength], char16_t jamo) noexcept
    {
        if (jamo == 0)
            return -1;
        for (size_t tableIndex = 0; tableIndex < TableLength; ++tableIndex)
        {
            if (jamoTable[tableIndex] == jamo)
                return static_cast<int>(tableIndex);
        }
        return -1;
    }

    inline HangulSyllableParts splitHangulSyllable(char16_t syllable) noexcept
    {
        HangulSyllableParts parts;
        if (!isHangulSyllable(syllable))
            return parts;
        const int syllableOffset = syllable - HANGUL_SYLLABLE_FIRST;
        parts.initialIndex = syllableOffset / (HANGUL_MEDIAL_COUNT * HANGUL_FINAL_COUNT);
        parts.medialIndex = (syllableOffset / HANGUL_FINAL_COUNT) % HANGUL_MEDIAL_COUNT;
        parts.finalIndex = syllableOffset % HANGUL_FINAL_COUNT;
        return parts;
    }

    inline char16_t joinHangulSyllable(int initialIndex, int medialIndex, int finalIndex) noexcept
    {
        return static_cast<char16_t>(HANGUL_SYLLABLE_FIRST + (initialIndex * HANGUL_MEDIAL_COUNT + medialIndex) * HANGUL_FINAL_COUNT + finalIndex);
    }

    /// The jamo two typed jamo make together, or 0 when the pair does not join.
    template <size_t PairCount>
    inline char16_t combineHangulJamo(const HangulJamoPair (&jamoPairs)[PairCount], char16_t firstJamo, char16_t secondJamo) noexcept
    {
        for (const HangulJamoPair &jamoPair : jamoPairs)
        {
            if (jamoPair.firstJamo == firstJamo && jamoPair.secondJamo == secondJamo)
                return jamoPair.combinedJamo;
        }
        return 0;
    }

    /// The pair a compound jamo was typed as, or nullptr when it is a single jamo.
    template <size_t PairCount>
    inline const HangulJamoPair *findHangulCompound(const HangulJamoPair (&jamoPairs)[PairCount], char16_t combinedJamo) noexcept
    {
        for (const HangulJamoPair &jamoPair : jamoPairs)
        {
            if (jamoPair.combinedJamo == combinedJamo)
                return &jamoPair;
        }
        return nullptr;
    }

    /**
     * One 두벌식 keystroke. `previousCharacter` is the character before the caret, and is only
     * passed while it is the syllable being composed -- the keyboard tracks that, because a syllable
     * finished earlier, or one the caret was moved back to, must not be reopened by the next key.
     *
     * Returns what REPLACES `previousCharacter`: one character when the jamo joined it (가 + ㄱ ->
     * 각), two when a final consonant moved on to start the next syllable (각 + ㅏ -> 가가, 닭 + ㅏ ->
     * 달가). Returns an empty string when the jamo does not join, and the caller simply inserts it.
     */
    inline std::u16string composeHangulJamo(char16_t previousCharacter, char16_t typedJamo)
    {
        if (isHangulConsonantJamo(typedJamo))
        {
            if (isHangulSyllable(previousCharacter))
            {
                const HangulSyllableParts parts = splitHangulSyllable(previousCharacter);
                if (parts.finalIndex == 0)
                {
                    // ㄸ ㅃ ㅉ can begin a syllable but never end one, so they stay out of the final.
                    const int finalIndex = hangulJamoIndex(HANGUL_FINAL_JAMO, typedJamo);
                    if (finalIndex > 0)
                        return std::u16string(1, joinHangulSyllable(parts.initialIndex, parts.medialIndex, finalIndex));
                    return std::u16string();
                }
                const char16_t compoundFinal = combineHangulJamo(HANGUL_COMPOUND_FINALS, HANGUL_FINAL_JAMO[parts.finalIndex], typedJamo);
                if (compoundFinal != 0)
                    return std::u16string(1, joinHangulSyllable(parts.initialIndex, parts.medialIndex, hangulJamoIndex(HANGUL_FINAL_JAMO, compoundFinal)));
            }
            return std::u16string();
        }
        if (!isHangulVowelJamo(typedJamo))
            return std::u16string();

        const int typedMedialIndex = hangulJamoIndex(HANGUL_MEDIAL_JAMO, typedJamo);
        // A lone consonant takes the vowel as its syllable: ㄱ + ㅏ -> 가.
        if (isHangulConsonantJamo(previousCharacter))
        {
            const int initialIndex = hangulJamoIndex(HANGUL_INITIAL_JAMO, previousCharacter);
            if (initialIndex >= 0)
                return std::u16string(1, joinHangulSyllable(initialIndex, typedMedialIndex, 0));
            return std::u16string();
        }
        // Two lone vowels can still make one: ㅗ + ㅏ -> ㅘ.
        if (isHangulVowelJamo(previousCharacter))
        {
            const char16_t compoundVowel = combineHangulJamo(HANGUL_COMPOUND_MEDIALS, previousCharacter, typedJamo);
            return compoundVowel != 0 ? std::u16string(1, compoundVowel) : std::u16string();
        }
        if (!isHangulSyllable(previousCharacter))
            return std::u16string();

        const HangulSyllableParts parts = splitHangulSyllable(previousCharacter);
        if (parts.finalIndex == 0)
        {
            // 고 + ㅏ -> 과: the vowel compounds, or the key starts a syllable of its own.
            const char16_t compoundVowel = combineHangulJamo(HANGUL_COMPOUND_MEDIALS, HANGUL_MEDIAL_JAMO[parts.medialIndex], typedJamo);
            if (compoundVowel != 0)
                return std::u16string(1, joinHangulSyllable(parts.initialIndex, hangulJamoIndex(HANGUL_MEDIAL_JAMO, compoundVowel), 0));
            return std::u16string();
        }
        // The final consonant was really the next syllable's initial: 각 + ㅏ -> 가가. A compound
        // final gives up only its second half: 닭 + ㅏ -> 달가.
        const char16_t finalJamo = HANGUL_FINAL_JAMO[parts.finalIndex];
        int keptFinalIndex = 0;
        char16_t movingJamo = finalJamo;
        if (const HangulJamoPair *compoundFinal = findHangulCompound(HANGUL_COMPOUND_FINALS, finalJamo))
        {
            keptFinalIndex = hangulJamoIndex(HANGUL_FINAL_JAMO, compoundFinal->firstJamo);
            movingJamo = compoundFinal->secondJamo;
        }
        const int movingInitialIndex = hangulJamoIndex(HANGUL_INITIAL_JAMO, movingJamo);
        if (movingInitialIndex < 0)
            return std::u16string();
        std::u16string replacement;
        replacement += joinHangulSyllable(parts.initialIndex, parts.medialIndex, keptFinalIndex);
        replacement += joinHangulSyllable(movingInitialIndex, typedMedialIndex, 0);
        return replacement;
    }

    /// Backspace inside the syllable being composed, one jamo at a time, in reverse typing order:
    /// 닭 -> 달 -> 다 -> ㄷ, and 과 -> 고. Returns 0 when nothing is left, so the character goes.
    inline char16_t decomposeHangulOneStep(char16_t composedCharacter) noexcept
    {
        if (isHangulSyllable(composedCharacter))
        {
            const HangulSyllableParts parts = splitHangulSyllable(composedCharacter);
            if (parts.finalIndex != 0)
            {
                const HangulJamoPair *compoundFinal = findHangulCompound(HANGUL_COMPOUND_FINALS, HANGUL_FINAL_JAMO[parts.finalIndex]);
                const int remainingFinalIndex = compoundFinal ? hangulJamoIndex(HANGUL_FINAL_JAMO, compoundFinal->firstJamo) : 0;
                return joinHangulSyllable(parts.initialIndex, parts.medialIndex, remainingFinalIndex);
            }
            if (const HangulJamoPair *compoundMedial = findHangulCompound(HANGUL_COMPOUND_MEDIALS, HANGUL_MEDIAL_JAMO[parts.medialIndex]))
                return joinHangulSyllable(parts.initialIndex, hangulJamoIndex(HANGUL_MEDIAL_JAMO, compoundMedial->firstJamo), 0);
            return HANGUL_INITIAL_JAMO[parts.initialIndex];
        }
        if (const HangulJamoPair *compoundVowel = findHangulCompound(HANGUL_COMPOUND_MEDIALS, composedCharacter))
            return compoundVowel->firstJamo;
        return 0;
    }

    namespace HangulSearchDetail
    {
        inline char16_t lowerAscii(char16_t character) noexcept
        {
            return (character >= u'A' && character <= u'Z') ? static_cast<char16_t>(character - u'A' + u'a') : character;
        }

        /// A medial that is the first half of `labelMedialIndex`'s compound, or the same medial.
        inline bool medialStartsWith(int labelMedialIndex, int typedMedialIndex) noexcept
        {
            if (labelMedialIndex == typedMedialIndex)
                return true;
            const HangulJamoPair *compoundMedial = findHangulCompound(HANGUL_COMPOUND_MEDIALS, HANGUL_MEDIAL_JAMO[labelMedialIndex]);
            return compoundMedial != nullptr && compoundMedial->firstJamo == HANGUL_MEDIAL_JAMO[typedMedialIndex];
        }

        /// One query character against one label character, anywhere but the query's end.
        inline bool characterMatches(char16_t labelCharacter, char16_t queryCharacter) noexcept
        {
            if (lowerAscii(labelCharacter) == lowerAscii(queryCharacter))
                return true;
            // 초성: a lone consonant stands for any syllable that begins with it.
            if (isHangulConsonantJamo(queryCharacter) && isHangulSyllable(labelCharacter))
                return HANGUL_INITIAL_JAMO[splitHangulSyllable(labelCharacter).initialIndex] == queryCharacter;
            return false;
        }

        /**
         * The query's LAST character, which may still be mid-composition. 두벌식 shows every
         * intermediate state, so a player typing 피카 passes through 핔 -- whose final ㅋ is really
         * the next syllable's initial -- and a player typing 과 passes through 고. Each of those
         * should keep finding the name it is on the way to, not drop it for a keystroke.
         */
        inline bool lastCharacterMatches(const std::u16string &label, size_t labelIndex, char16_t queryCharacter) noexcept
        {
            const char16_t labelCharacter = label[labelIndex];
            if (characterMatches(labelCharacter, queryCharacter))
                return true;
            if (!isHangulSyllable(queryCharacter) || !isHangulSyllable(labelCharacter))
                return false;
            const HangulSyllableParts queryParts = splitHangulSyllable(queryCharacter);
            const HangulSyllableParts labelParts = splitHangulSyllable(labelCharacter);
            if (queryParts.initialIndex != labelParts.initialIndex)
                return false;
            if (queryParts.finalIndex == 0)
                return medialStartsWith(labelParts.medialIndex, queryParts.medialIndex);
            if (queryParts.medialIndex != labelParts.medialIndex)
                return false;
            const char16_t queryFinal = HANGUL_FINAL_JAMO[queryParts.finalIndex];
            // 닭 on the way: the typed final is the first half of the label's compound final.
            if (labelParts.finalIndex != 0)
            {
                const HangulJamoPair *compoundFinal = findHangulCompound(HANGUL_COMPOUND_FINALS, HANGUL_FINAL_JAMO[labelParts.finalIndex]);
                return compoundFinal != nullptr && compoundFinal->firstJamo == queryFinal;
            }
            // 핔 on the way to 피카: the typed final begins the label's NEXT syllable.
            if (labelIndex + 1 >= label.size() || !isHangulSyllable(label[labelIndex + 1]))
                return false;
            return HANGUL_INITIAL_JAMO[splitHangulSyllable(label[labelIndex + 1]).initialIndex] == queryFinal;
        }
    }

    /// Whether `term` appears in `label` the way a Korean player would expect a search to find it:
    /// exactly, case-insensitively for ASCII, by 초성 ("ㅍㅋㅊ" finds 피카츄, and so does "피ㅋㅊ"),
    /// and with the last syllable still being composed. An empty term matches everything.
    inline bool hangulSearchContains(const std::u16string &label, const std::u16string &term) noexcept
    {
        if (term.empty())
            return true;
        if (term.size() > label.size())
            return false;
        for (size_t labelStart = 0; labelStart + term.size() <= label.size(); ++labelStart)
        {
            size_t termIndex = 0;
            while (termIndex + 1 < term.size() && HangulSearchDetail::characterMatches(label[labelStart + termIndex], term[termIndex]))
                ++termIndex;
            if (termIndex + 1 == term.size() && HangulSearchDetail::lastCharacterMatches(label, labelStart + termIndex, term[termIndex]))
                return true;
        }
        return false;
    }
}

namespace Utils
{
    /// The particle pairs the messages use. Each picks its first form after a final consonant and
    /// its second after a vowel: 을/를, 은/는, 이/가, 과/와, and (으)로 -- which takes 로 after ㄹ too.
    enum class KoreanParticle : uint8_t
    {
        Object,    // 을 / 를
        Topic,     // 은 / 는
        Subject,   // 이 / 가
        Companion, // 과 / 와
        Direction  // 으로 / 로
    };

    namespace KoreanParticleDetail
    {
        enum class WordEnding : uint8_t
        {
            FinalConsonant,
            FinalRieul, // ㄹ: a final consonant, but (으)로 treats it as a vowel
            Vowel,
            Unknown
        };

        /// How a word ends when it is READ ALOUD in Korean -- which is what a particle agrees with.
        /// A digit ends as its Korean name does (일, 삼, 육, 칠, 팔 end in a consonant), and a Latin
        /// letter as its Korean letter name (엘, 엠, 엔, 알); punctuation that closes a word is
        /// skipped. Anything else is Unknown, and gets the "을(를)" form that is right either way.
        inline WordEnding wordEnding(const std::u16string &word) noexcept
        {
            size_t characterIndex = word.size();
            while (characterIndex > 0)
            {
                const char16_t character = word[characterIndex - 1];
                // A parenthetical is read past, not into: "태초마을 (88)" takes the particle of 태초마을.
                if (character == u')')
                {
                    const size_t openIndex = word.rfind(u'(', characterIndex - 1);
                    if (openIndex != std::u16string::npos && openIndex > 0)
                    {
                        characterIndex = openIndex;
                        continue;
                    }
                }
                if (character == u' ' || character == u'"' || character == u'\'' || character == u')' || character == u']' || character == u'.')
                {
                    --characterIndex;
                    continue;
                }
                if (isHangulSyllable(character))
                {
                    const int finalIndex = splitHangulSyllable(character).finalIndex;
                    if (finalIndex == 0)
                        return WordEnding::Vowel;
                    return HANGUL_FINAL_JAMO[finalIndex] == u'ㄹ' ? WordEnding::FinalRieul : WordEnding::FinalConsonant;
                }
                if (isHangulConsonantJamo(character))
                    return character == u'ㄹ' ? WordEnding::FinalRieul : WordEnding::FinalConsonant;
                if (isHangulVowelJamo(character))
                    return WordEnding::Vowel;
                if (character >= u'0' && character <= u'9')
                {
                    // 영 일 이 삼 사 오 육 칠 팔 구
                    constexpr WordEnding digitEndings[10] = {WordEnding::FinalConsonant, WordEnding::FinalRieul, WordEnding::Vowel, WordEnding::FinalConsonant, WordEnding::Vowel, WordEnding::Vowel, WordEnding::FinalConsonant, WordEnding::FinalRieul, WordEnding::FinalRieul, WordEnding::Vowel};
                    return digitEndings[character - u'0'];
                }
                const char16_t upperLetter = (character >= u'a' && character <= u'z') ? static_cast<char16_t>(character - u'a' + u'A') : character;
                if (upperLetter >= u'A' && upperLetter <= u'Z')
                {
                    // 엘 알 end in ㄹ, 엠 엔 in another consonant; every other letter name ends in a vowel.
                    if (upperLetter == u'L' || upperLetter == u'R')
                        return WordEnding::FinalRieul;
                    if (upperLetter == u'M' || upperLetter == u'N')
                        return WordEnding::FinalConsonant;
                    return WordEnding::Vowel;
                }
                return WordEnding::Unknown;
            }
            return WordEnding::Unknown;
        }
    }

    /// The particle that agrees with `word`, ready to append: koreanParticleFor("피카츄", Object) is
    /// "를", koreanParticleFor("리자몽", Object) is "을". `word` is UTF-8, as every message is built.
    inline const char *koreanParticleFor(const std::u16string &word, KoreanParticle particle) noexcept
    {
        using KoreanParticleDetail::WordEnding;
        const WordEnding ending = KoreanParticleDetail::wordEnding(word);
        const bool hasFinal = ending == WordEnding::FinalConsonant || ending == WordEnding::FinalRieul;
        const bool unknown = ending == WordEnding::Unknown;
        switch (particle)
        {
        case KoreanParticle::Object:
            return unknown ? "을(를)" : hasFinal ? "을" : "를";
        case KoreanParticle::Topic:
            return unknown ? "은(는)" : hasFinal ? "은" : "는";
        case KoreanParticle::Subject:
            return unknown ? "이(가)" : hasFinal ? "이" : "가";
        case KoreanParticle::Companion:
            return unknown ? "과(와)" : hasFinal ? "과" : "와";
        case KoreanParticle::Direction:
            return unknown ? "(으)로" : ending == WordEnding::FinalConsonant ? "으로" : "로";
        }
        return "";
    }

    inline const char *koreanParticleFor(const std::string &word, KoreanParticle particle)
    {
        return koreanParticleFor(utf8ToUtf16(word), particle);
    }

    /// `word` with its agreeing particle appended: withKoreanParticle("피카츄", Object) is "피카츄를".
    inline std::string withKoreanParticle(const std::string &word, KoreanParticle particle)
    {
        return word + koreanParticleFor(word, particle);
    }
}

#endif // UTILS_HANGULTEXT_H
