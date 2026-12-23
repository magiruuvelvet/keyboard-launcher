# keyboard-launcher: jmdict plugin

Revision 4, 2026-12-21. Base specifications: [`0001-initial.md`](0001-initial.md), [`0002-bundled-plugins.md`](0002-bundled-plugins.md) section 2.

## 1. Scope

One plugin, `jmdict`, looks up Japanese words in JMdict and single kanji in KANJIDIC2, both published by the EDRDG under CC BY-SA 4.0. The user downloads the files. The plugin ships no dictionary data. It replaces the former `kiten` plugin and its libkiten dependency.

| Setting | Default | Meaning |
|---|---|---|
| `jmdict` | none | Path of `JMdict.gz` or the uncompressed XML, a path setting. |
| `kanjidic` | none | Path of `kanjidic2.xml.gz` or the uncompressed XML, a path setting. |
| `languages` | the host's preferred languages | BCP 47 tags in order of preference that select gloss and meaning languages (section 3). |
| `icon` | `accessories-dictionary` | Image of word items, an icon theme name or a path. |

- `create` fails with a diagnostic when neither `jmdict` nor `kanjidic` is set.
- A source is recognized as gzip by its signature, not by its file name.

Example trigger: regex `ja(?:\s+(.*))?`. Capture 1 is the query text. The layout is `list`.

## 2. Sources and index

### 2.1 Build

- Right after `create`, a plugin-owned thread builds an index from each configured source. `destroy` stops it.
- Until both indexes are ready, a query with text reports a plugin diagnostic stating that the dictionary is being loaded and yields no items. Help items (section 7) need only the code descriptions and show once JMdict's index is ready.
- A missing or unreadable source, a malformed document, a document without entries or characters, or a decompressed size above 1 GiB fails that source's build. Every later query reports a diagnostic that states the file and the problem, and the cause is logged. The next query after a failure starts a new build. The other source stays usable.
- An index lives for the instance's lifetime. Changes to a source during that time go unnoticed until the instance is created again.

### 2.2 Cache

- Each index is written to the instance's private directory as `jmdict.index` or `kanjidic.index`.
- A cache file is valid while the source's size and modification time, the plugin's index format version and the resolved language list (section 3) equal the values recorded in it. A valid cache replaces the build. An invalid, unreadable or corrupt cache is rebuilt, the reason logged.
- New cache files are written under a temporary name in the same directory and renamed into place. A failed write is logged and leaves the in-memory index usable.
- A typical instance has `private_dir: "persistent"`. With a temporary one, every instance creation builds again.

### 2.3 Data taken from JMdict

- An entry holds spellings, readings and senses. Spellings and readings tagged search-only (`sK`, `sk`) match queries but are not shown.
- A sense holds glosses in one language, that of its first gloss. Glosses without a language are English.
- A sense's codes are the entity names of its own `field`, `misc` and `dial` elements, in document order without duplicates.
- An entry's codes are the entity names of the `pos`, `misc`, `field` and `dial` elements of all its senses. Only English senses carry `pos`, and the codes apply to the whole entry regardless of the gloss language shown.
- An entry is common when one of its spellings or readings carries `ichi1`, `news1`, `spec1`, `spec2` or `gai1`. Its frequency band is the lowest `nfXX` number among them, absent otherwise.
- The code descriptions are the texts of the DTD's entity declarations.

### 2.4 Data taken from KANJIDIC2

- Literal, stroke count (the first), grade, old JLPT level, frequency rank, classical radical number, on readings (`ja_on`), kun readings (`ja_kun`), nanori and meanings by language. Meanings without `m_lang` are English.

## 3. Languages

- Each tag of `languages` maps by its primary language subtag to JMdict's ISO 639-2/B code and to KANJIDIC2's ISO 639-1 code. A tag with no data in a source is ignored for that source and logged once.
- English is appended as the last language when the list lacks it. An empty list means English only.
- Indexes hold glosses and meanings of the resolved languages only.
- An entry shows the senses of the first resolved language it has senses in. A kanji shows the meanings of the first resolved language it has meanings in.

## 4. Query

### 4.1 Parsing

- Every `(…)` group of the capture is a code filter (section 6). The rest is the search text.
- The search text splits into terms on the whitespace of 0001's filter services. A term containing a kana or kanji code point is a Japanese term, every other term a Latin term.
- An empty search text shows help items (section 7).
- Every term has to match for an entry to match.

### 4.2 Matching words

- A Japanese term matches a spelling or reading. Spellings, readings and Japanese terms compare after mapping katakana to hiragana. Its tier is exact, prefix or substring, in that order.
- A Japanese term ending in kana is also deinflected (section 5). A candidate matches exactly when it equals a spelling or reading of an entry carrying the candidate's class. This counts as the tier deinflected, which sits between exact and prefix.
- A Latin term matches the glosses of the senses shown (section 3). Glosses compare after Unicode simple case folding, the same folding 0001's filter services apply. Tiers, best first: the whole gloss equals the term sequence, whole word, word prefix, substring. Word boundaries follow 0001's `filter rank`, and a parenthesized part of a gloss such as `(a) dose` doesn't count towards whole-gloss equality.

### 4.3 Order of words

Entries are ordered by:

1. the worst tier among the Japanese terms, then among the Latin terms,
2. common before uncommon,
3. the index of the first sense with the best Latin match, then the index of that gloss in its sense,
4. the frequency band, absent last,
5. the shorter matched spelling or reading,
6. JMdict's entry sequence number.

A gloss's match is the worst tier of the Latin terms in that gloss. The matched spelling or reading of key 5 is the shortest one reaching the first Japanese term's tier, or the deinflection candidate. A key whose terms the query lacks compares equal for every entry.

### 4.4 Kanji

- Typed kanji are the distinct kanji of the Japanese terms in query order, which have an entry in KANJIDIC2.
- Kanji hits are other kanji whose meanings in the shown language match every Latin term of a query with at least one (section 4.2 tiers), or whose on or kun reading equals a kana-only Japanese term after mapping katakana to hiragana and removing the `.` and `-` markers. A reading match counts as the best tier.
- Kanji hits are ordered by tier, then frequency rank (unranked last), then grade (absent last), then code point.
- A query with a code filter shows no kanji items.

### 4.5 Item cap

With cap `c` and `k` typed kanji, the list holds, in this order:

1. up to `c - min(k, c)` word items,
2. the first `min(k, c)` typed kanji,
3. kanji hits up to the remaining cap.

A search text of a single kanji code point with an entry in KANJIDIC2, as its only term, puts that kanji before the word items. Otherwise the many words containing the kanji would push its item out of view.

The search checks `is canceled` regularly and stops without pushing when the generation is canceled.

## 5. Deinflection

- Deinflection rewrites the end of a term through rules compiled into the plugin. A rule replaces a suffix by another, requires the current form to be of one of its input types and yields a form of its output type. Types are the dictionary classes of JMdict (`v1`, `v5k`, …, `vs-i`, `adj-i`, …) plus intermediate stems that only chain further.
- Every distinct (form, type) pair is visited once, which keeps the search finite.
- A form whose type is a dictionary class is a candidate. A candidate ending in `する` with the class `vs-i` or `vs-s` also yields the text before `する` as a candidate for entries with `vs`. So does the term itself when it ends in `する`, without labels.
- An entry reached by several candidates takes the one with the shortest chain.
- Every rule carries a label such as "past" or "polite". A candidate's labels are those of its chain, innermost first and outermost last, such as "negative, past" for `書かなかった`.
- `v1-s` counts as `v1`.
- The rule set covers the dictionary classes `v1`, `v5*` including `v5aru`, `v5k-s`, `v5r-i` and `v5u-s`, `vk`, `vs-i`, `vs-s`, `vz`, `adj-i` and `adj-ix`, and these forms: polite, negative, past, te, tari, conditional (`ば`, `たら`), volitional, imperative, potential, passive, causative, causative-passive and their short forms, desire (`たい`, which chains as `adj-i`), progressive (`ている`, `てる`), completion (`てしまう`, `ちゃう`, `じゃう`), `ないで`, `なくて`, `ず`, and for adjectives `く`, `くて`, `ければ`, `さ`, `そう` and polite `です` after any adjective form.

## 6. Code filters

- A group's content splits on commas and the whitespace of section 4.1, empty parts dropped. `(,n, vs,)` equals `(vs,n)`. Several groups add up.
- An entry has to carry every requested code. Codes compare exactly, case included.
- `P` is a pseudo-code for common entries (section 2.3).
- A code that is neither an entity name of section 2.3 carried by some entry nor `P` reports a plugin diagnostic that states it and yields no items, help items included.
- A group still open at the end of the capture filters nothing and narrows the help items to codes starting with its last part.
- Filtering happens before the item cap.

## 7. Help items

Shown when the search text is empty, for an empty capture and for one of filter groups only.

- The first item, keyed `/help`, explains the syntax: a word, reading or meaning to look up, and `(n,vs)` groups that filter by code in any order.
- One item per code follows, keyed `/code/` and the code, titled `(code)`, with the DTD's description as subtitle, untranslated like the dictionary data. `P` is among them with a translated description and the number of common entries. Codes appear by the number of entries carrying them, most first, then by name.
- An open group narrows the code items to codes starting with its last part. Complete groups without search text narrow them to the codes given.
- A code item completes to the current capture with the group appended and a trailing space, the trigger's text before the capture kept. An unset capture appends a space to the query before the group. Help items have no actions.
- While JMdict's index is being built, an empty search text shows nothing. Without a JMdict source or after its build failed, it shows only the syntax item, without the filter part.

## 8. Items

### 8.1 Word items

- The key is `/word/` and the entry sequence number in decimal.
- The title is the shown spellings joined by `、`, then ` 【` and the shown readings joined by `、` and `】`. An entry without shown spellings has only its readings, without brackets.
- The subtitle is the shown senses joined by a space. Each sense is a prefix and its glosses joined by `, `. The prefix is the sense number and the sense's codes, joined by `,` in parentheses, then a space, for example `(1,biol) cell (2,comp) cell`. A single sense has no number, for example `(food) ramen`. A sense without a number and codes has no prefix. A deinflected match starts the subtitle with its labels joined by `, ` and ` · `.
- The image is `icon`.

| Label | Copies |
|---|---|
| Copy | Title, a newline and the subtitle. |
| Copy word | The first shown spelling, else the first reading. |
| Copy reading | The readings text of the title. Only for entries with shown spellings. |
| Copy meanings | The senses text of the subtitle, without labels. |

### 8.2 Kanji items

- The key is `/kanji/` and the literal. The image is the literal as a text image.
- The title is the on readings joined by `、`, ` · ` and the kun readings joined by `、`, leaving out an empty group. A kanji without readings has the literal as title.
- The subtitle is the shown meanings joined by `, `, then each present detail after ` · `: the stroke count (`9 strokes`), the grade (`grade 2`), the JLPT level (`JLPT 4`), the radical number (`radical 184`) and the nanori joined by `、`. The detail texts are translated.

| Label | Copies |
|---|---|
| Copy | The literal, a space, the title, a newline and the subtitle. |
| Copy kanji | The literal. |
| Copy readings | The title, unless it is the literal. |
| Copy meanings | The meanings part of the subtitle, when present. |

Every action returns "hide".

## 9. Rejected alternatives

- libkiten was rejected for its lack of cancellation, its process-wide static state, its Qt and KDE Frameworks dependencies and its prefix-only matching.
- Shipping XJDIC's `vconj` file for deinflection was rejected as not sustainable: its rules carry no word class.
