#include "plugins/jmdict/jmdict_gz.h"
#include "test_plugin.h"
#include "test_scratch.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <fcntl.h>
#include <sys/stat.h>

namespace {

constexpr std::string_view WORDS_HEAD = R"xml(<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE JMdict [
<!ELEMENT JMdict (entry*)>
<!ATTLIST gloss xml:lang CDATA "eng">
<!ENTITY n "noun (common) (futsuumeishi)">
<!ENTITY v1 "Ichidan verb">
<!ENTITY v5k "Godan verb with 'ku' ending">
<!ENTITY vs "noun or participle which takes the aux. verb suru">
<!ENTITY vs-i "suru verb - included">
<!ENTITY adj-i "adjective (keiyoushi)">
<!ENTITY vt "transitive verb">
<!ENTITY sK "search-only kanji form">
<!ENTITY uk "word usually written using kana alone">
<!ENTITY food "food, cooking">
<!ENTITY biol "biology">
<!ENTITY comp "computing">
<!ENTITY surname "family or surname">
]>
<JMdict>
)xml";

// 食べる's German sense and 書く's English-only senses select languages. みた reaches 三田 exactly,
// 見る deinflected, 御岳 by prefix and 海棚 as substring. the dose, ぜ and zeta entries order by
// the later sort keys
constexpr std::string_view WORDS_BODY = R"xml(<entry><ent_seq>1000</ent_seq>
<k_ele><keb>食べる</keb><ke_pri>ichi1</ke_pri><ke_pri>nf05</ke_pri></k_ele>
<r_ele><reb>たべる</reb><re_pri>ichi1</re_pri></r_ele>
<sense><pos>&v1;</pos><pos>&vt;</pos><gloss>to eat</gloss></sense>
<sense><gloss>to live on (e.g. a salary)</gloss></sense>
<sense><gloss xml:lang="ger">essen</gloss></sense>
</entry>
<entry><ent_seq>1001</ent_seq>
<k_ele><keb>書く</keb><ke_pri>ichi1</ke_pri></k_ele>
<r_ele><reb>かく</reb></r_ele>
<sense><pos>&v5k;</pos><pos>&vt;</pos><gloss>to write</gloss></sense>
</entry>
<entry><ent_seq>1002</ent_seq>
<k_ele><keb>勉強</keb><ke_pri>ichi1</ke_pri></k_ele>
<r_ele><reb>べんきょう</reb></r_ele>
<sense><pos>&n;</pos><pos>&vs;</pos><gloss>study</gloss></sense>
</entry>
<entry><ent_seq>1003</ent_seq>
<k_ele><keb>為る</keb><ke_inf>&sK;</ke_inf></k_ele>
<r_ele><reb>する</reb><re_pri>ichi1</re_pri></r_ele>
<sense><pos>&vs-i;</pos><misc>&uk;</misc><gloss>to do</gloss></sense>
</entry>
<entry><ent_seq>1004</ent_seq>
<k_ele><keb>高い</keb><ke_pri>ichi1</ke_pri></k_ele>
<r_ele><reb>たかい</reb></r_ele>
<sense><pos>&adj-i;</pos><gloss>high</gloss><gloss>tall</gloss></sense>
<sense><gloss>expensive</gloss></sense>
</entry>
<entry><ent_seq>1005</ent_seq>
<r_ele><reb>ラーメン</reb><re_pri>gai1</re_pri></r_ele>
<sense><pos>&n;</pos><field>&food;</field><gloss>ramen</gloss></sense>
</entry>
<entry><ent_seq>1006</ent_seq>
<k_ele><keb>三田</keb></k_ele><r_ele><reb>みた</reb></r_ele>
<sense><pos>&n;</pos><gloss>Mita</gloss></sense>
</entry>
<entry><ent_seq>1007</ent_seq>
<k_ele><keb>見る</keb></k_ele><r_ele><reb>みる</reb></r_ele>
<sense><pos>&v1;</pos><gloss>to see</gloss></sense>
</entry>
<entry><ent_seq>1008</ent_seq>
<k_ele><keb>御岳</keb></k_ele><r_ele><reb>みたけ</reb></r_ele>
<sense><pos>&n;</pos><gloss>sacred peak</gloss></sense>
</entry>
<entry><ent_seq>1009</ent_seq>
<k_ele><keb>海棚</keb></k_ele><r_ele><reb>うみたな</reb></r_ele>
<sense><pos>&n;</pos><gloss>sea shelf</gloss></sense>
</entry>
<entry><ent_seq>1010</ent_seq>
<k_ele><keb>一服</keb></k_ele><r_ele><reb>いっぷく</reb></r_ele>
<sense><pos>&n;</pos><gloss>(a) dose</gloss></sense>
</entry>
<entry><ent_seq>1011</ent_seq>
<k_ele><keb>服用量</keb><ke_pri>ichi1</ke_pri></k_ele><r_ele><reb>ふくようりょう</reb></r_ele>
<sense><pos>&n;</pos><gloss>dose of medicine</gloss></sense>
</entry>
<entry><ent_seq>1012</ent_seq>
<k_ele><keb>投与量</keb></k_ele><r_ele><reb>とうよりょう</reb></r_ele>
<sense><pos>&n;</pos><gloss>doses</gloss></sense>
</entry>
<entry><ent_seq>1013</ent_seq>
<k_ele><keb>細胞</keb></k_ele><r_ele><reb>さいぼう</reb></r_ele>
<sense><pos>&n;</pos><field>&biol;</field><misc>&uk;</misc><gloss>cell</gloss></sense>
<sense><pos>&n;</pos><gloss>unit</gloss></sense>
<sense><field>&comp;</field><gloss>node</gloss></sense>
</entry>
<entry><ent_seq>3001</ent_seq><r_ele><reb>ぜき</reb></r_ele><sense><pos>&n;</pos><gloss>ze six</gloss></sense></entry>
<entry><ent_seq>3002</ent_seq><r_ele><reb>ぜか</reb></r_ele><sense><pos>&n;</pos><gloss>ze five</gloss></sense></entry>
<entry><ent_seq>3003</ent_seq><r_ele><reb>ぜおお</reb></r_ele><sense><pos>&n;</pos><gloss>ze four</gloss></sense></entry>
<entry><ent_seq>3004</ent_seq><r_ele><reb>ぜえ</reb><re_pri>spec1</re_pri></r_ele><sense><pos>&n;</pos><gloss>ze three</gloss></sense></entry>
<entry><ent_seq>3005</ent_seq><r_ele><reb>ぜう</reb><re_pri>news1</re_pri><re_pri>nf01</re_pri></r_ele><sense><pos>&n;</pos><gloss>ze one</gloss></sense></entry>
<entry><ent_seq>3006</ent_seq><r_ele><reb>ぜい</reb><re_pri>news1</re_pri><re_pri>nf02</re_pri></r_ele><sense><pos>&n;</pos><gloss>ze two</gloss></sense></entry>
<entry><ent_seq>4001</ent_seq><r_ele><reb>ぞう</reb></r_ele><sense><pos>&n;</pos><gloss>beta</gloss></sense><sense><gloss>zeta function</gloss></sense></entry>
<entry><ent_seq>4002</ent_seq><r_ele><reb>ぞい</reb></r_ele><sense><pos>&n;</pos><gloss>alpha</gloss><gloss>zeta function</gloss></sense></entry>
<entry><ent_seq>4003</ent_seq><r_ele><reb>ぞあ</reb></r_ele><sense><pos>&n;</pos><gloss>zeta function</gloss></sense></entry>
)xml";

constexpr std::string_view WORDS_TAIL = "</JMdict>\n";

// 食 and 喰 share the meaning "eat" and the kun reading く.う, 乂 has neither readings nor meanings
constexpr std::string_view KANJIDIC = R"xml(<?xml version="1.0" encoding="UTF-8"?>
<kanjidic2>
<header><file_version>4</file_version></header>
<character><literal>食</literal>
<radical><rad_value rad_type="classical">184</rad_value><rad_value rad_type="nelson_c">9</rad_value></radical>
<misc><grade>2</grade><stroke_count>9</stroke_count><stroke_count>10</stroke_count><freq>328</freq><jlpt>4</jlpt></misc>
<reading_meaning><rmgroup>
<reading r_type="pinyin">shi2</reading><reading r_type="ja_on">ショク</reading><reading r_type="ja_on">ジキ</reading>
<reading r_type="ja_kun">く.う</reading><reading r_type="ja_kun">た.べる</reading>
<meaning>eat</meaning><meaning>food</meaning><meaning m_lang="fr">manger</meaning>
</rmgroup><nanori>け</nanori><nanori>じき</nanori></reading_meaning></character>
<character><literal>高</literal>
<radical><rad_value rad_type="classical">189</rad_value></radical>
<misc><grade>2</grade><stroke_count>10</stroke_count><freq>129</freq><jlpt>4</jlpt></misc>
<reading_meaning><rmgroup>
<reading r_type="ja_on">コウ</reading><reading r_type="ja_kun">たか.い</reading><reading r_type="ja_kun">-だか</reading>
<meaning>tall</meaning><meaning>high</meaning><meaning>expensive</meaning><meaning m_lang="fr">haut</meaning>
</rmgroup></reading_meaning></character>
<character><literal>喰</literal>
<radical><rad_value rad_type="classical">30</rad_value></radical>
<misc><stroke_count>12</stroke_count></misc>
<reading_meaning><rmgroup>
<reading r_type="ja_kun">く.う</reading><reading r_type="ja_kun">く.らう</reading>
<meaning>eat</meaning><meaning>drink</meaning>
</rmgroup></reading_meaning></character>
<character><literal>乂</literal>
<radical><rad_value rad_type="classical">4</rad_value></radical>
<misc><stroke_count>2</stroke_count></misc>
</character>
</kanjidic2>
)xml";

std::string words_document(std::string_view body = WORDS_BODY) {
    return std::string{WORDS_HEAD} + std::string{body} + std::string{WORDS_TAIL};
}

void write_gzip(const std::string &path, std::string_view content) {
    const jmdict_gz gz = jmdict_gz_open(path.c_str(), "wb1");
    REQUIRE(gz != nullptr);
    std::size_t done = 0;
    while (done < content.size()) {
        const std::size_t chunk = std::min<std::size_t>(content.size() - done, 1u << 20);
        REQUIRE(jmdict_gz_write(gz, content.data() + done, static_cast<u32>(chunk)) == static_cast<s32>(chunk));
        done += chunk;
    }
    REQUIRE(jmdict_gz_close(gz) == 0);
}

// a scratch directory with both sources as plain XML, and a recorder pointing at them
struct jmdict_fixture final {
    test_scratch_dir scratch;
    std::string words = paths_join(this->scratch.path, "JMdict.xml");
    std::string kanjidic = paths_join(this->scratch.path, "kanjidic2.xml");
    std::string private_dir = paths_join(this->scratch.path, "private");
    test_recorder rec;

    explicit jmdict_fixture() {
        test_write_file(this->words, words_document());
        test_write_file(this->kanjidic, KANJIDIC);
        REQUIRE(::mkdir(this->private_dir.c_str(), 0700) == 0);
        this->rec.plugin = "jmdict";
        this->rec.private_dir = this->private_dir;
        this->rec.settings = {{"jmdict", this->words}, {"kanjidic", this->kanjidic}};
    }
};

void query(test_plugin_session *session, std::optional<std::string_view> capture) {
    const std::string full = capture.has_value() ? "ja " + std::string{*capture} : std::string{"ja"};
    // sanitizer builds index the EDRDG releases slowly
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{120};
    for (;;) {
        session->rec->items.clear();
        session->rec->diagnostics.clear();
        test_session_match(session, full, capture);
        if (!session->rec->items.empty() || session->rec->diagnostics.empty()) {
            return;
        }
        REQUIRE(std::chrono::steady_clock::now() < deadline);
        std::this_thread::sleep_for(std::chrono::milliseconds{5});
    }
}

// a text query keeps the help query below from finding a source still loading
void wait_ready(test_plugin_session *session) {
    query(session, "\xE3\x82\x90"); // ゐ, found nowhere
}

std::vector<std::string> titles_of(const test_recorder &rec) {
    std::vector<std::string> titles;
    for (const result_item &item : rec.items) {
        titles.push_back(item.title);
    }
    return titles;
}

std::vector<std::string> keys_of(const test_recorder &rec) {
    std::vector<std::string> keys;
    for (const result_item &item : rec.items) {
        keys.push_back(item.key);
    }
    return keys;
}

std::string subtitle_of(const test_recorder &rec, std::string_view key) {
    for (const result_item &item : rec.items) {
        if (item.key == key) {
            return item.subtitle;
        }
    }
    return "<absent>";
}

std::vector<std::string> copied(const result_item &item) {
    std::vector<std::string> texts;
    for (const result_action &action : item.actions) {
        texts.push_back(action.args.empty() ? std::string{} : action.args[0]);
    }
    return texts;
}

// rewrites path with content and gives it back its previous modification time
void rewrite_keeping_mtime(const std::string &path, std::string_view content) {
    struct stat st{};
    REQUIRE(::stat(path.c_str(), &st) == 0);
    test_write_file(path, content);
    const struct timespec times[2] = {st.st_atim, st.st_mtim};
    REQUIRE(::utimensat(AT_FDCWD, path.c_str(), times, 0) == 0);
}

} // namespace

TEST_CASE("jmdict: create fails without any source", "[plugins][jmdict]") {
    test_recorder rec;
    rec.plugin = "jmdict";
    CHECK(test_plugin_create_fails(&rec));
}

TEST_CASE("jmdict: sources are distinguished by the gzip signature, not by the file name", "[plugins][jmdict]") {
    jmdict_fixture f;
    const std::string gzip_xml = paths_join(f.scratch.path, "words.xml");
    const std::string plain_gz = paths_join(f.scratch.path, "kanji.gz");
    write_gzip(gzip_xml, words_document());
    test_write_file(plain_gz, KANJIDIC);
    f.rec.settings = {{"jmdict", gzip_xml}, {"kanjidic", plain_gz}};

    test_plugin_session session{&f.rec};
    query(&session, "食べる");
    CHECK(keys_of(f.rec) == std::vector<std::string>{"/word/1000", "/kanji/食"});
    CHECK(f.rec.diagnostics.empty());
}

TEST_CASE("jmdict: a failed source reports its problem while the other one works", "[plugins][jmdict]") {
    jmdict_fixture f;

    SECTION("a malformed document") {
        test_write_file(f.words, std::string{WORDS_HEAD} + "<entry><ent_seq>1</ent_seq>");
        test_plugin_session session{&f.rec};
        query(&session, "高");
        CHECK(f.rec.diagnostics.size() == 1);
        CHECK(keys_of(f.rec) == std::vector<std::string>{"/kanji/高"});
    }

    SECTION("a missing file") {
        f.rec.settings = {{"jmdict", paths_join(f.scratch.path, "absent.gz")}, {"kanjidic", f.kanjidic}};
        test_plugin_session session{&f.rec};
        query(&session, "高");
        CHECK(f.rec.diagnostics.size() == 1);
        CHECK(keys_of(f.rec) == std::vector<std::string>{"/kanji/高"});
    }

    SECTION("a document decompressing to more than 1 GiB") {
        // whitespace inside the root element keeps the document well-formed up to the limit
        const jmdict_gz gz = jmdict_gz_open(f.kanjidic.c_str(), "wb1");
        REQUIRE(gz != nullptr);
        REQUIRE(jmdict_gz_write(gz, "<kanjidic2>", 11) == 11);
        const std::string spaces(std::size_t{1} << 20, ' ');
        for (u32 i = 0; i < 1024; ++i) {
            REQUIRE(
                jmdict_gz_write(gz, spaces.data(), static_cast<u32>(spaces.size())) == static_cast<s32>(spaces.size()));
        }
        REQUIRE(jmdict_gz_close(gz) == 0);
        test_plugin_session session{&f.rec};
        query(&session, "高い");
        CHECK(f.rec.diagnostics.size() == 1);
        CHECK(keys_of(f.rec) == std::vector<std::string>{"/word/1004"});
    }
}

TEST_CASE("jmdict: the cache replaces the build while source and languages are unchanged", "[plugins][jmdict]") {
    jmdict_fixture f;
    {
        test_plugin_session session{&f.rec};
        query(&session, "かく");
        REQUIRE(subtitle_of(f.rec, "/word/1001") == "to write");
    }

    std::vector<std::string> names;
    REQUIRE(test_list_dir(f.private_dir, &names));
    CHECK(names == std::vector<std::string>{"jmdict.index", "kanjidic.index"});

    // a same-sized change under the old modification time is invisible to the cache check
    std::string changed = words_document();
    changed.replace(changed.find("to write"), 8, "to wrote");

    SECTION("an unchanged source reuses the cache") {
        rewrite_keeping_mtime(f.words, changed);
        test_plugin_session session{&f.rec};
        query(&session, "かく");
        CHECK(subtitle_of(f.rec, "/word/1001") == "to write");
    }

    SECTION("a changed size rebuilds") {
        changed.replace(changed.find("to wrote"), 8, "to scribble");
        test_write_file(f.words, changed);
        test_plugin_session session{&f.rec};
        query(&session, "かく");
        CHECK(subtitle_of(f.rec, "/word/1001") == "to scribble");
    }

    SECTION("a changed modification time rebuilds") {
        rewrite_keeping_mtime(f.words, changed);
        const struct timespec times[2] = {{0, UTIME_NOW}, {1000000000, 5}};
        REQUIRE(::utimensat(AT_FDCWD, f.words.c_str(), times, 0) == 0);
        test_plugin_session session{&f.rec};
        query(&session, "かく");
        CHECK(subtitle_of(f.rec, "/word/1001") == "to wrote");
    }

    SECTION("changed languages rebuild") {
        f.rec.settings.emplace_back("languages", "de");
        test_plugin_session session{&f.rec};
        query(&session, "たべる");
        CHECK(subtitle_of(f.rec, "/word/1000") == "essen");
    }

    SECTION("a corrupted cache rebuilds") {
        rewrite_keeping_mtime(f.words, changed);
        const std::string cache = paths_join(f.private_dir, "jmdict.index");
        std::optional<std::string> bytes = test_read_file(cache);
        REQUIRE(bytes.has_value());
        bytes->back() = static_cast<char>(bytes->back() ^ 0x5a);
        test_write_file(cache, *bytes);
        test_plugin_session session{&f.rec};
        query(&session, "かく");
        CHECK(subtitle_of(f.rec, "/word/1001") == "to wrote");
    }
}

TEST_CASE("jmdict: search-only spellings match but don't show", "[plugins][jmdict]") {
    jmdict_fixture f;
    test_plugin_session session{&f.rec};
    query(&session, "為る");
    CHECK(titles_of(f.rec) == std::vector<std::string>{"する"});
}

TEST_CASE("jmdict: glosses show in the first language with data, English last", "[plugins][jmdict]") {
    jmdict_fixture f;
    // xx has no data and is skipped, de maps to JMdict's ger and KANJIDIC2's de, which has none
    f.rec.languages = {"en-US"};
    f.rec.settings.emplace_back("languages", "xx-YY");
    f.rec.settings.emplace_back("languages", "de-AT");
    test_plugin_session session{&f.rec};

    query(&session, "たべる");
    CHECK(subtitle_of(f.rec, "/word/1000") == "essen");
    query(&session, "書く");
    CHECK(subtitle_of(f.rec, "/word/1001") == "to write");
    query(&session, "高");
    CHECK(subtitle_of(f.rec, "/kanji/高").starts_with("tall, high, expensive"));
}

TEST_CASE("jmdict: katakana spellings match hiragana and katakana terms", "[plugins][jmdict]") {
    jmdict_fixture f;
    test_plugin_session session{&f.rec};
    query(&session, "ラーメン");
    CHECK(titles_of(f.rec) == std::vector<std::string>{"ラーメン"});
    query(&session, "らーめん");
    CHECK(titles_of(f.rec) == std::vector<std::string>{"ラーメン"});
}

TEST_CASE("jmdict: Japanese tiers order exact, deinflected, prefix, substring", "[plugins][jmdict]") {
    jmdict_fixture f;
    test_plugin_session session{&f.rec};
    query(&session, "みた");
    CHECK(keys_of(f.rec) == std::vector<std::string>{"/word/1006", "/word/1007", "/word/1008", "/word/1009"});
    CHECK(subtitle_of(f.rec, "/word/1007") == "past \xC2\xB7 to see");
}

TEST_CASE("jmdict: a whole-gloss match ignores parenthesized parts and comes first", "[plugins][jmdict]") {
    jmdict_fixture f;
    test_plugin_session session{&f.rec};
    query(&session, "DOSE");
    CHECK(keys_of(f.rec) == std::vector<std::string>{"/word/1010", "/word/1011", "/word/1012"});
}

TEST_CASE("jmdict: equal tiers order by commonness, band, key length and sequence", "[plugins][jmdict]") {
    jmdict_fixture f;
    test_plugin_session session{&f.rec};
    query(&session, "ぜ");
    CHECK(
        keys_of(f.rec) ==
        std::vector<std::string>{"/word/3005", "/word/3006", "/word/3004", "/word/3001", "/word/3002", "/word/3003"});
}

TEST_CASE("jmdict: equal tiers order by the sense, then the gloss of the best match", "[plugins][jmdict]") {
    jmdict_fixture f;
    test_plugin_session session{&f.rec};
    query(&session, "zeta");
    CHECK(keys_of(f.rec) == std::vector<std::string>{"/word/4003", "/word/4002", "/word/4001"});
}

TEST_CASE("jmdict: deinflected matches carry their labels, innermost first", "[plugins][jmdict]") {
    jmdict_fixture f;
    test_plugin_session session{&f.rec};
    const std::string dot = " \xC2\xB7 ";

    query(&session, "書かなかった");
    CHECK(subtitle_of(f.rec, "/word/1001") == "negative, past" + dot + "to write");
    query(&session, "勉強しました");
    CHECK(subtitle_of(f.rec, "/word/1002") == "polite, past" + dot + "study");
    query(&session, "食べたかったです");
    CHECK(subtitle_of(f.rec, "/word/1000").starts_with("desire, past, polite" + dot + "(1) to eat"));
    query(&session, "高くない");
    CHECK(subtitle_of(f.rec, "/word/1004").starts_with("negative" + dot + "(1) high"));
}

TEST_CASE("jmdict: code groups filter entries", "[plugins][jmdict]") {
    jmdict_fixture f;
    test_plugin_session session{&f.rec};

    query(&session, "(,n, vs,) study");
    CHECK(keys_of(f.rec) == std::vector<std::string>{"/word/1002"});
    query(&session, "study (v1)");
    CHECK(f.rec.items.empty());
    CHECK(f.rec.diagnostics.empty());
    query(&session, "(P)ぜ");
    CHECK(keys_of(f.rec) == std::vector<std::string>{"/word/3005", "/word/3006", "/word/3004"});
    query(&session, "(vt) 食べる");
    CHECK(keys_of(f.rec) == std::vector<std::string>{"/word/1000"});
}

TEST_CASE("jmdict: JMnedict names match only with a name code", "[plugins][jmdict]") {
    jmdict_fixture f;
    const std::string names = paths_join(f.scratch.path, "JMnedict.xml");
    test_write_file(f.words, words_document(R"xml(<entry><ent_seq>5001</ent_seq>
<k_ele><keb>三田</keb></k_ele><r_ele><reb>みた</reb></r_ele>
<sense><misc>&surname;</misc><gloss>Mita (JMdict)</gloss></sense>
</entry>
<entry><ent_seq>6000</ent_seq>
<k_ele><keb>三田海岸</keb></k_ele><r_ele><reb>みたかいがん</reb></r_ele>
<sense><pos>&n;</pos><misc>&surname;</misc><gloss>Mitakaigan</gloss></sense>
</entry>
)xml"));
    test_write_file(names, R"xml(<?xml version="1.0"?>
<!DOCTYPE JMnedict [
<!ELEMENT JMnedict (entry*)>
<!ENTITY masc "male given name or forename">
<!ENTITY surname "family or surname">
]>
<JMnedict>
<entry><ent_seq>5001</ent_seq>
<k_ele><keb>三田</keb></k_ele><r_ele><reb>みた</reb></r_ele>
<trans><name_type>&surname;</name_type><trans_det>Mita</trans_det></trans>
</entry>
<entry><ent_seq>5002</ent_seq>
<k_ele><keb>見田</keb></k_ele><r_ele><reb>みた</reb><re_pri>spec1</re_pri></r_ele>
<trans><name_type>&surname;</name_type><trans_det>Mita</trans_det></trans>
</entry>
<entry><ent_seq>5003</ent_seq>
<k_ele><keb>三田村</keb></k_ele><r_ele><reb>みたむら</reb></r_ele>
<trans><name_type>&surname;</name_type><trans_det>Mitamura</trans_det></trans>
</entry>
<entry><ent_seq>5004</ent_seq>
<k_ele><keb>美太</keb></k_ele><r_ele><reb>みた</reb></r_ele>
<trans><name_type>&masc;</name_type><trans_det>Mita</trans_det></trans>
</entry>
</JMnedict>
)xml");
    f.rec.settings.emplace_back("jmnedict", names);
    test_plugin_session session{&f.rec};

    query(&session, "(surname) みた");
    CHECK(keys_of(f.rec) == std::vector<std::string>{"/word/5001", "/word/5002", "/word/6000", "/word/5003"});
    CHECK(subtitle_of(f.rec, "/word/5001") == "(surname) Mita (JMdict)");
    REQUIRE(f.rec.items.size() == 4);
    CHECK(f.rec.items[0].image.ref == "accessories-dictionary");
    CHECK(f.rec.items[1].image.kind == image_kind::text);
    CHECK(f.rec.items[1].image.ref == "名");
    query(&session, "みた");
    CHECK(keys_of(f.rec) == std::vector<std::string>{"/word/5001", "/word/6000"});
    query(&session, "(P) みた");
    CHECK(f.rec.items.empty());
    query(&session, "(P,surname) みた");
    CHECK(keys_of(f.rec) == std::vector<std::string>{"/word/5002"});
    query(&session, "(n,surname) みた");
    CHECK(keys_of(f.rec) == std::vector<std::string>{"/word/6000"});
    query(&session, "(masc) mita");
    CHECK(keys_of(f.rec) == std::vector<std::string>{"/word/5004"});

    query(&session, std::nullopt);
    REQUIRE(keys_of(f.rec) == std::vector<std::string>{"/help", "/code/n", "/code/P", "/code/surname", "/code/masc"});
    CHECK(f.rec.items[1].title == "(n)");
    CHECK(f.rec.items[3].title == "(surname) \xC2\xB7 JMnedict name");
    CHECK(f.rec.items[3].image.kind == image_kind::text);
    CHECK(f.rec.items[3].image.ref == "名");
    CHECK(f.rec.items[3].completion == "ja (surname) ");
}

TEST_CASE("jmdict: an unknown code reports a diagnostic and yields no items", "[plugins][jmdict]") {
    jmdict_fixture f;
    test_plugin_session session{&f.rec};
    wait_ready(&session);
    test_session_match(&session, "ja (n,xyz) study", "(n,xyz) study");
    CHECK(f.rec.diagnostics.size() == 1);
    CHECK(f.rec.items.empty());
}

TEST_CASE("jmdict: help explains the syntax and lists the codes by entries, then name", "[plugins][jmdict]") {
    jmdict_fixture f;
    test_plugin_session session{&f.rec};
    wait_ready(&session);

    query(&session, std::nullopt);
    REQUIRE(f.rec.items.size() > 2);
    CHECK(f.rec.items[0].key == "/help");
    CHECK(!f.rec.items[0].subtitle.empty());
    CHECK(f.rec.items[1].title == "(n)");
    CHECK(f.rec.items[1].completion == "ja (n) ");

    query(&session, "(v");
    CHECK(
        keys_of(f.rec) ==
        std::vector<std::string>{"/help", "/code/v1", "/code/vt", "/code/v5k", "/code/vs", "/code/vs-i"});
    REQUIRE(f.rec.items.size() > 1);
    CHECK(f.rec.items[1].completion == "ja (v1) ");

    query(&session, "(food,P)");
    CHECK(keys_of(f.rec) == std::vector<std::string>{"/help", "/code/P", "/code/food"});
    CHECK(f.rec.items[2].subtitle == "food, cooking");
    CHECK(f.rec.items[2].completion == "ja (food,P)(food) ");
}

TEST_CASE("jmdict: without JMdict, help is the syntax item alone", "[plugins][jmdict]") {
    jmdict_fixture f;
    f.rec.settings = {{"kanjidic", f.kanjidic}};
    test_plugin_session session{&f.rec};
    query(&session, std::nullopt);
    REQUIRE(f.rec.items.size() == 1);
    CHECK(f.rec.items[0].key == "/help");
    CHECK(f.rec.items[0].subtitle.empty());
}

TEST_CASE("jmdict: typed kanji follow the words in query order", "[plugins][jmdict]") {
    jmdict_fixture f;
    test_plugin_session session{&f.rec};
    query(&session, "高食");
    CHECK(keys_of(f.rec) == std::vector<std::string>{"/kanji/高", "/kanji/食"});
}

TEST_CASE("jmdict: a single typed kanji precedes the words", "[plugins][jmdict]") {
    jmdict_fixture f;
    test_plugin_session session{&f.rec};
    query(&session, "食");
    CHECK(keys_of(f.rec) == std::vector<std::string>{"/kanji/食", "/word/1000"});
    query(&session, "食 eat");
    CHECK(keys_of(f.rec) == std::vector<std::string>{"/word/1000", "/kanji/食", "/kanji/喰"});

    f.rec.item_cap = 1;
    query(&session, "食");
    CHECK(keys_of(f.rec) == std::vector<std::string>{"/kanji/食"});
}

TEST_CASE("jmdict: kanji hits match by meaning or by a reading without markers", "[plugins][jmdict]") {
    jmdict_fixture f;
    test_plugin_session session{&f.rec};
    query(&session, "eat");
    CHECK(keys_of(f.rec) == std::vector<std::string>{"/word/1000", "/kanji/食", "/kanji/喰"});
    query(&session, "クウ");
    CHECK(keys_of(f.rec) == std::vector<std::string>{"/kanji/食", "/kanji/喰"});
    query(&session, "しょく");
    CHECK(keys_of(f.rec) == std::vector<std::string>{"/kanji/食"});
}

TEST_CASE("jmdict: typed kanji take their place from the word items within the cap", "[plugins][jmdict]") {
    jmdict_fixture f;
    f.rec.item_cap = 2;
    test_plugin_session session{&f.rec};
    query(&session, "食べる");
    CHECK(keys_of(f.rec) == std::vector<std::string>{"/word/1000", "/kanji/食"});

    f.rec.item_cap = 1;
    query(&session, "高食");
    CHECK(keys_of(f.rec) == std::vector<std::string>{"/kanji/高"});
}

TEST_CASE("jmdict: word items show spellings, readings and numbered senses", "[plugins][jmdict]") {
    jmdict_fixture f;
    test_plugin_session session{&f.rec};
    query(&session, "食べる");
    REQUIRE(!f.rec.items.empty());
    const result_item &item = f.rec.items[0];
    const std::string title = "食べる 【たべる】";
    const std::string senses = "(1) to eat (2) to live on (e.g. a salary)";
    CHECK(item.title == title);
    CHECK(item.subtitle == senses);
    CHECK(copied(item) == std::vector<std::string>{title + "\n" + senses, "食べる", "たべる", senses});

    query(&session, "ラーメン");
    REQUIRE(f.rec.items.size() == 1);
    CHECK(copied(f.rec.items[0]) == std::vector<std::string>{"ラーメン\n(food) ramen", "ラーメン", "(food) ramen"});
}

TEST_CASE("jmdict: each sense shows its own codes, from a build and from the cache", "[plugins][jmdict]") {
    jmdict_fixture f;
    for (u32 run = 0; run < 2; ++run) {
        test_plugin_session session{&f.rec};
        query(&session, "細胞");
        CHECK(subtitle_of(f.rec, "/word/1013") == "(1,biol,uk) cell (2) unit (3,comp) node");
    }
}

TEST_CASE("jmdict: kanji items show readings, meanings and details", "[plugins][jmdict]") {
    jmdict_fixture f;
    test_plugin_session session{&f.rec};
    const std::string dot = " \xC2\xB7 ";

    query(&session, "食");
    REQUIRE(keys_of(f.rec) == std::vector<std::string>{"/kanji/食", "/word/1000"});
    const result_item &food = f.rec.items[0];
    const std::string title = "ショク、ジキ" + dot + "く.う、た.べる";
    const std::string subtitle =
        "eat, food" + dot + "9 strokes" + dot + "grade 2" + dot + "JLPT 4" + dot + "radical 184" + dot + "け、じき";
    CHECK(food.title == title);
    CHECK(food.subtitle == subtitle);
    CHECK(food.image.kind == image_kind::text);
    CHECK(food.image.ref == "食");
    CHECK(copied(food) == std::vector<std::string>{"食 " + title + "\n" + subtitle, "食", title, "eat, food"});

    query(&session, "乂");
    REQUIRE(f.rec.items.size() == 1);
    CHECK(f.rec.items[0].title == "乂");
    CHECK(f.rec.items[0].subtitle == "2 strokes" + dot + "radical 4");
    CHECK(copied(f.rec.items[0]) == std::vector<std::string>{"乂 乂\n2 strokes" + dot + "radical 4", "乂"});
}

TEST_CASE("jmdict: the EDRDG releases index and answer lookups", "[.][plugins][jmdict][edrdg]") {
    const test_scratch_dir scratch;
    test_recorder rec;
    rec.plugin = "jmdict";
    rec.private_dir = scratch.path;
    rec.settings = {
        {"jmdict", std::string{KBD_LAUNCHER_TEST_EDRDG_DIR} + "/JMdict.gz"},
        {"jmnedict", std::string{KBD_LAUNCHER_TEST_EDRDG_DIR} + "/JMnedict.xml.gz"},
        {"kanjidic", std::string{KBD_LAUNCHER_TEST_EDRDG_DIR} + "/kanjidic2.xml.gz"},
    };

    test_plugin_session session{&rec};
    query(&session, "食べた");
    REQUIRE(!rec.items.empty());
    CHECK(rec.items[0].title.starts_with("食べる"));
    CHECK(rec.diagnostics.empty());
    query(&session, "eat");
    const std::vector<std::string> titles = titles_of(rec);
    CHECK(std::find(titles.begin(), titles.end(), "食べる 【たべる】") != titles.end());
    query(&session, "食");
    const std::vector<std::string> keys = keys_of(rec);
    CHECK(std::find(keys.begin(), keys.end(), "/kanji/食") != keys.end());
    query(&session, "(surname) 田中");
    REQUIRE(!rec.items.empty());
    CHECK(rec.items[0].title == "田中 【たなか】");
    CHECK(rec.diagnostics.empty());
}
