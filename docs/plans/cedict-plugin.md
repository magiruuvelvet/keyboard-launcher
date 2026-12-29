# keyboard-launcher: cedict plugin

Revision 1, 2026-12-29. Base specifications: [`0001-initial.md`](0001-initial.md), [`0002-bundled-plugins.md`](0002-bundled-plugins.md) section 2.

## 1. Scope

The plugin `cedict` looks up Chinese words in CC-CEDICT and Han characters in Unihan. The user downloads the files. The plugin doesn't contain dictionary data. CC-CEDICT has the license CC BY-SA 4.0. Unihan has the Unicode License.

| Setting | Default | Meaning |
|---|---|---|
| `cedict` | none | Path of the CC-CEDICT file, gzip or uncompressed text, a path setting. |
| `unihan` | none | Path of `Unihan.zip`, a path setting. |
| `script` | from the host's preferred languages | `traditional` or `simplified`, the preferred script (section 3). |
| `prefer_labels` | empty | Labels that rank an entry higher (section 6.3). |
| `avoid_labels` | empty | Labels that rank an entry lower (section 6.3). |
| `label_conflict` | `neutral` | `avoid`, `prefer` or `neutral`, the rank of an entry with a preferred and an avoided label. |
| `prefer_readings` | empty | Kinds of reading notes shown before the other readings (section 4.3). |
| `avoid_readings` | empty | Kinds of reading notes shown after the other readings (section 4.3). |
| `cantonese` | `jyutping` | `jyutping` or `yale`, the romanization of Cantonese readings (section 5). |
| `icon` | `accessories-dictionary` | Image of word items, an icon theme name or a path. |

`create` fails with a diagnostic in these cases:

- `cedict` and `unihan` are both unset.
- `script`, `label_conflict` or another setting has an invalid value.
- `script` is unset and the preferred languages don't specify a script. The diagnostic requests a value for `script`.
- A label is in `prefer_labels` and `avoid_labels`, or a kind is in `prefer_readings` and `avoid_readings`.

Example trigger: regex `zh(?:\s+(.*))?`. Capture 1 is the query text. The layout is `list`.

## 2. Sources and index

### 2.1 Build

- After `create`, a plugin-owned thread builds an index from each configured source. `destroy` stops the thread.
- A query with text requires the indexes of all configured sources. Help items (section 7) require only the CC-CEDICT index.
- While a required index is being built, the query reports a diagnostic that the dictionary is loading. It doesn't return items.
- The build of a source fails if the file is missing, unreadable or malformed, if it doesn't contain entries, or if the decompressed size is above 1 GiB.
- After a failed build, every query reports a diagnostic with the file and the problem. The next query starts a new build. The other source remains usable.
- An index exists for the lifetime of the instance. The plugin doesn't detect changes to a source during that time.

### 2.2 Cache

- Each index is a file in the private directory of the instance: `cedict.index` and `unihan.index`.
- A cache file is valid if the size and modification time of the source and the index format version are equal to the recorded values. The plugin rebuilds an invalid, unreadable or corrupt cache file and logs the reason.
- The plugin writes a cache file under a temporary name in the same directory and then renames it. A failed write is logged. The index in memory remains usable.

### 2.3 File recognition

- The signature identifies a gzip file. The file name has no effect.
- The archive `Unihan.zip` must contain `Unihan_Readings.txt`, `Unihan_IRGSources.txt`, `Unihan_Variants.txt` and `Unihan_DictionaryLikeData.txt`. The plugin ignores other members and doesn't extract files to disk.

## 3. Script

- `script` selects the preferred script. If it is unset, the first preferred language of the host that specifies a script selects it.
- Only tags with the language `zh` can specify a script. A script subtag has priority over the region.
- `Hans`, `CN` and `SG` result in simplified. `Hant`, `TW`, `HK` and `MO` result in traditional.
- `zh` without one of these subtags doesn't specify a script.
- The leading form of an entry is the form in the preferred script. If the Han terms of the query match only the other form, that form is the leading form.

## 4. CC-CEDICT data

### 4.1 Entries

- A line has the form `Traditional Simplified [pinyin] /sense/sense/` (v1) or `Traditional Simplified [[pinyin]] /sense/sense/` (v2). One file can contain both forms.
- Lines that start with `#` are comments. The plugin ignores them.
- `;` separates the glosses of a sense. A `;` inside parentheses or brackets doesn't separate glosses.
- The traditional form, the simplified form and the pinyin together identify an entry. The pinyin comparison is case-sensitive.
- An entry is a proper noun if its pinyin starts with an uppercase letter, the first syllable has a tone digit, and the first character of the word is a Han character.
- Braces in the word and the pinyin group sections. They are not part of the displayed or compared text.

### 4.2 Pinyin

- All displayed pinyin has tone marks. This includes references and readings inside glosses.
- `u:` and `v` are `ü`. Tone 5 has no mark.
- The tone mark is on `a` or `e`, else on the `o` of `ou`, else on the last vowel. A syllable without a vowel has the mark on its first `m` or `n`.
- `r5` is the suffix `r` of the previous syllable: `hua1 r5` is `huār`.
- Displayed pinyin keeps the word spacing of the file. An apostrophe separates a joined syllable that starts with `a`, `e` or `o` from the previous syllable: `Xi1an1` is `Xī'ān`.
- `xx5` means that the entry has no reading.

### 4.3 Reading notes

- A reading note has the form `<kind> pr. [pinyin]`, for example `Taiwan pr. [le4 se4]`. The kind is the text before `pr.`.
- A sense, or a part of a sense between `;`, is a reading note only if it contains nothing else. `,` and ` or ` separate multiple readings. The plugin removes the note from the senses and adds its readings to the entry.
- Any other text with `pr.` remains in the sense. Examples are notes for one sense, notes with a condition and `Tai-lo pr.`, which is the Taiwanese source of a loanword.
- The readings of an entry are its own reading, then the reading notes in file order. Kinds in `prefer_readings` move before the own reading. Kinds in `avoid_readings` move to the end. The order inside each group is the file order.
- Pinyin search matches every reading of an entry. The settings have no effect on matching.

### 4.4 Labels

- A label is a text in parentheses that occurs at the start of at least one sense or gloss in the file. Several parenthesized texts in sequence are all at the start.
- An entry has a label if the text is at the start or the end of one of its senses or glosses.
- Commas separate combined labels: `(Tw, HK)` contains `Tw` and `HK`.
- These spellings are equal: `Tw` and `Taiwan`, `HK` and `Hong Kong`, `coll.` and `colloquial`. The first spelling is the displayed one in filters and help items. The alias also applies to the kinds of reading notes.
- Labels compare exactly, including case.

### 4.5 References and classifiers

- A reference has the form `Traditional|Simplified[pinyin]` or `Word[pinyin]`. The displayed text is the form in the script of the leading form, a space and the pinyin.
- A sense that consists of `see` or a text ending in `variant of`, and one reference, also shows the target: `: ` and the senses of the target entry joined by `; `. The target's own references are not expanded. If the file doesn't contain the target, the sense remains unchanged.
- Target lookup ignores spaces and hyphens in the pinyin.
- `CL:` introduces classifiers. They are not a sense. The displayed text is `classifier ` and the references joined by `、`. The word "classifier" is translated.

## 5. Unihan data

| Detail | Field |
|---|---|
| Meanings | `kDefinition` |
| Mandarin readings | `kMandarin`, `kHanyuPinlu`, `kTGHZ2013`, in this order, without duplicates |
| Cantonese readings | `kCantonese` |
| Strokes | `kTotalStrokes`, the first value |
| Radical | `kRSUnicode`, the radical number of the first value |
| Grade | `kGradeLevel`, the Hong Kong primary school grade |
| Simplified forms | `kSimplifiedVariant`, without the character itself |
| Traditional forms | `kTraditionalVariant`, without the character itself |
| Frequency | the counts in `kHanyuPinlu` |

- If a character has none of the three Mandarin fields, its readings are from `kXHC1983`, else from `kHanyuPinyin`.
- A reading in the neutral tone is not shown if the character also has the same syllable with a tone.
- Unihan provides Cantonese readings in Jyutping, which marks tones with digits. `cantonese` selects the displayed romanization:
  - `jyutping` shows the readings of Unihan without changes, including the tone digits.
  - `yale` converts the readings to Yale with tone marks. `faat3` is `faat`, `hang4` is `hàhng`. The conversion changes some spellings: `jyut6` is `yuht`.
- Variant links apply in both directions. If only one of two characters contains the link, the other character shows it too.
- A character without meanings and Mandarin readings has no item.

## 6. Query

### 6.1 Parsing

- Every `(…)` group of the capture is a label filter (section 6.5). The rest is the search text.
- Whitespace separates terms, as in the filter services of 0001. A term with a Han character is a Han term. Every other term is a Latin term.
- An empty search text shows help items (section 7).
- An entry matches if every Han term matches and the Latin terms match together, either as pinyin or as English.

### 6.2 Matching

Tiers, best first:

| Tier | Han term | Pinyin | English |
|---|---|---|---|
| exact | equals the traditional or simplified form | equals a reading | equals a gloss |
| word | | | whole words of a gloss |
| prefix | prefix of a form | prefix of a reading | word prefixes of a gloss |
| substring | substring of a form | part of a reading that starts at a syllable | substring of a gloss |

- Pinyin comparison ignores case. `v`, `u:` and `ü` are equal.
- The query can contain tone digits, tone marks or no tones. A tone in the query must equal the tone of that syllable. A syllable without a tone in the query matches every tone.
- The query can contain syllables with or without spaces. A space, hyphen or apostrophe in the query matches only between two syllables: `xi an` matches `xī'ān` but not `xiān`.
- `hua1r5`, `hua1 r5` and `huar1` match `huār`.
- A Latin query that equals a form without Han characters is an exact pinyin match, for example `996`.
- English comparison uses Unicode simple case folding. Word boundaries are those of `filter rank` in 0001. Parenthesized text in a gloss doesn't count for the exact tier.

### 6.3 Label rank

- An entry is preferred if at least one sense has a label from `prefer_labels`.
- An entry is avoided if every sense has a label from `avoid_labels`.
- `label_conflict` specifies the rank of an entry that is preferred and avoided.
- The ranks are preferred, neutral, avoided, in this order.
- A label or kind in a setting that doesn't occur in the file has no effect and is logged once.

### 6.4 Order of words

1. The worst tier of the Han terms and the Latin match.
2. The label rank.
3. Proper nouns after other entries.
4. Pinyin matches before English matches. An entry with both uses the better tier, and pinyin if the tiers are equal.
5. For English matches, the index of the first sense with the best match, then the index of the gloss.
6. The shorter word, in characters.
7. The higher character frequency. The frequency of a word is the lowest `kHanyuPinlu` count of its characters with the syllable of the entry. An absent count is 0. Without the Unihan index, this key has no effect.
8. The position in the file.

### 6.5 Label filters

- Commas separate the labels in a group. Spaces are part of a label: `(Internet slang, Tw)` contains two labels. Multiple groups add up.
- An entry matches only if it has every requested label.
- A text that is not a label (section 4.4) results in a diagnostic with that text. The query doesn't return items.
- An open group at the end of the capture doesn't filter. It limits the help items to labels that start with its last part.
- Filters apply before the item cap.
- Without the CC-CEDICT index, a filter results in a diagnostic that filters require `cedict`.

### 6.6 Characters

- Typed characters are the distinct Han characters of the Han terms, in query order, that have a Unihan item.
- Character hits are other characters that match all Latin terms of a query without Han terms. A hit matches if the Latin terms equal a Mandarin reading, or if they match a meaning with the English tiers of section 6.2. `,` and `;` separate the meanings of a character.
- The order of character hits is the tier, pinyin before English, the higher character frequency, characters in the preferred script before their variants, the lower stroke count, the code point.
- Cantonese readings are not searchable.
- A query with a label filter doesn't show character items.

### 6.7 Item cap

With the cap `c` and `k` typed characters, the list contains, in this order:

1. up to `c - min(k, c)` word items,
2. the first `min(k, c)` typed characters,
3. character hits up to the remaining cap.

If the search text is one Han character with a Unihan item, that character item is before the word items.

The search checks `is canceled` regularly. It stops without a push when the generation is canceled.

## 7. Help items

Help items are shown for an empty search text. This includes a capture that contains only filter groups.

- The first item has the key `/help`. It explains the syntax: a word, pinyin or English text, and `(label)` groups.
- One item follows for each label with 20 or more entries. Its key is `/label/` and the label. Its title is `(label)`. Its subtitle is the number of entries.
- The order is the number of entries, most first, then the label.
- An open group limits the items to labels that start with its last part. In this case, and for complete groups, labels with fewer than 20 entries are also shown.
- A label item completes to the current capture with the group and a space appended. The text of the trigger before the capture remains. Help items have no actions.
- While the CC-CEDICT index is being built, an empty search text doesn't show items. Without that index, only the syntax item is shown, without the filter part.

## 8. Items

### 8.1 Word items

- The key is `/word/`, the traditional form, `|`, the simplified form and the pinyin of the file in brackets.
- The title is the leading form, `、` and the other form, then ` 【`, the readings joined by `、`, and `】`. Equal forms are shown once. An entry without readings has no brackets.
- A reading from a note starts with its kind: `垃圾 【lā jī、Taiwan lè sè】`. The kind is not translated.
- The subtitle is the senses joined by a space. A sense is a prefix and its glosses joined by `; `. The prefix is the sense number and the labels at the start of the sense, joined by `,` in parentheses, for example `(1,bound form) row; line`. A single sense has no number. Labels at other positions remain in the gloss.
- Classifiers of the entry are at the end of the subtitle after ` · `. In an entry with multiple senses, classifiers in parentheses inside a sense remain in that sense.
- The image is `icon`.

| Label | Copies |
|---|---|
| Copy | Title, a newline and the subtitle. |
| Copy traditional | The traditional form. |
| Copy simplified | The simplified form. |
| Copy pinyin | The first shown reading, without its kind. |
| Copy meanings | The subtitle. |

The action for the leading form is before the action for the other form. If the forms are equal, one action "Copy word" replaces both. "Copy pinyin" is absent if the entry has no readings.

### 8.2 Character items

- The key is `/character/` and the character. The image is the character as a text image.
- The title is the Mandarin readings joined by `、`. A character without readings has the character as title.
- The subtitle is the meanings, then each present detail after ` · `: the traditional forms (`traditional 發、髮`), the simplified forms (`simplified 发`), the strokes (`12 strokes`), the radical (`radical 105`), the grade (`grade 3`) and the Cantonese readings (`Cantonese faat3`, or `Cantonese faat` with `yale`). The detail texts are translated.

| Label | Copies |
|---|---|
| Copy | The character, a space, the title, a newline and the subtitle. |
| Copy character | The character. |
| Copy pinyin | The title, unless it is the character. |
| Copy meanings | The meanings, if present. |

Every action returns "hide".
